// MozTrap gateway (ESP32-S3)
// Receives ESP-NOW messages from nodes, ACKs each one, drops duplicates (same seq),
// and publishes JSON to MQTT over TLS. Also reads its own sensors (SCD40, BH1750)
// and publishes them to moztrap/gateway/env every ENV_PERIOD_MS.
// LD2410C presence moved to the node on 6 Dec (it needs the node's 5 V supply): it now arrives in each
// node message (Msg.presence) and goes out in moztrap/<node>/status.
#include <WiFi.h>
#include <Wire.h>
#include <BH1750.h>
#include <SparkFun_SCD4x_Arduino_Library.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <esp_now.h>
#include "msg.h"
#include "secrets.h"

#define I2C_SDA 15
#define I2C_SCL 16
#define ENV_PERIOD_MS 5000

BH1750 lightMeter(0x23);
SCD4x scd40;
static bool bhOk = false, scdOk = false;
static uint16_t co2 = 0;
static float scdT = NAN, scdRh = NAN;
static uint32_t lastEnv = 0;

struct Rx { Msg m; uint8_t mac[6]; uint32_t rx_ms; };   // rx_ms = when the gateway received it
static QueueHandle_t rxQueue;    // ESP-NOW callback -> ackTask
static QueueHandle_t pubQueue;   // ackTask -> loop() (MQTT publish, may be slow over TLS)
// Store-and-forward (E4): while MQTT/Internet is down, node messages wait in pubQueue and are sent
// when it comes back. 300 x 40 bytes = 12 KB RAM = about 10 min of one node at 1 message / 2 s.
#define PUB_QUEUE_LEN 300
#define PUB_PER_LOOP 20          // publish at most this many per loop() pass, so MQTT keep-alive still runs
static uint32_t pubDropped = 0;  // messages lost because the buffer was full
WiFiClientSecure tls;
PubSubClient mqtt(tls);

struct NodeState { char id[12]; uint32_t lastSeq; };
static NodeState nodes[8];
static int nodeCount = 0;

#if ESP_ARDUINO_VERSION_MAJOR >= 3
void onRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  const uint8_t *mac = info->src_addr;
#else
void onRecv(const uint8_t *mac, const uint8_t *data, int len) {
#endif
  if (len != sizeof(Msg)) return;
  Rx rx;
  memcpy(&rx.m, data, sizeof(Msg));
  memcpy(rx.mac, mac, 6);
  xQueueSend(rxQueue, &rx, 0);   // hand off to ackTask; never block inside the Wi-Fi callback
}

void ensurePeer(const uint8_t *mac) {
  if (esp_now_is_peer_exist(mac)) return;
  esp_now_peer_info_t p = {};
  memcpy(p.peer_addr, mac, 6);
  p.channel = 0;      // current channel
  p.encrypt = false;
  esp_now_add_peer(&p);
}

// A node waits for the ACK before it sends the next seq, so a retry copy always has the last seq
// (or, if very late, one just below it). A seq far below the last one, or back to 1, means the node
// rebooted and its counter restarted: accept it and follow the new count, or that node's data would
// be dropped for hours (until the new seq passes the old one).
#define DUP_WINDOW 8
bool isDuplicate(const Msg &m) {
  for (int i = 0; i < nodeCount; i++) {
    if (strncmp(nodes[i].id, m.node_id, sizeof(m.node_id)) == 0) {
      uint32_t last = nodes[i].lastSeq;
      if (m.seq == last) return true;                                           // retry copy
      if (m.seq < last && last - m.seq <= DUP_WINDOW && m.seq != 1) return true; // late retry copy
      if (m.seq < last) Serial.printf("%s restarted (seq %lu -> %lu)\n", nodes[i].id,
                                      (unsigned long)last, (unsigned long)m.seq);
      nodes[i].lastSeq = m.seq;
      return false;
    }
  }
  if (nodeCount < 8) {
    strncpy(nodes[nodeCount].id, m.node_id, sizeof(nodes[nodeCount].id) - 1);
    nodes[nodeCount++].lastSeq = m.seq;
  }
  return false;
}

// Non-blocking: at most one connect attempt every 5 s, so ESP-NOW ACKs keep flowing while MQTT is down.
void maintainMqtt() {
  static uint32_t lastTry = 0;
  static bool wasUp = false;
  if (mqtt.connected()) { wasUp = true; mqtt.loop(); return; }
  if (wasUp) {   // log why the link dropped: state -4 = keepalive timeout, -3 = TCP/TLS lost
    wasUp = false;
    Serial.printf("MQTT LOST state=%d  Wi-Fi %s  RSSI %d dBm  uptime %lus  buffered %u\n", mqtt.state(),
                  WiFi.status() == WL_CONNECTED ? "up" : "DOWN", WiFi.RSSI(), millis() / 1000,
                  (unsigned)uxQueueMessagesWaiting(pubQueue));
  }
  if (WiFi.status() != WL_CONNECTED) return;            // Wi-Fi auto-reconnects in the background
  if (lastTry && millis() - lastTry < 5000) return;
  lastTry = millis();
  Serial.print("MQTT connecting... ");
  String cid = "moztrap-gw-" + WiFi.macAddress();
  if (mqtt.connect(cid.c_str(), MQTT_USER, MQTT_PASSWORD, "moztrap/gateway/online", 1, true, "0")) {
    mqtt.publish("moztrap/gateway/online", "1", true);
    Serial.println("ok");
  } else {
    Serial.printf("failed rc=%d (Wi-Fi ch %d)\n", mqtt.state(), WiFi.channel());
  }
}

void initSensors() {
  Wire.begin(I2C_SDA, I2C_SCL);
  bhOk = lightMeter.begin(BH1750::CONTINUOUS_HIGH_RES_MODE, 0x23, &Wire);
  scdOk = scd40.begin(Wire);            // starts periodic measurement (new value every 5 s)
  Serial.printf("BH1750 %s  SCD40 %s\n", bhOk ? "ok" : "NOT FOUND", scdOk ? "ok" : "NOT FOUND");
}

void publishEnv() {
  if (scdOk && scd40.readMeasurement()) {   // true only when a fresh sample is ready
    co2 = scd40.getCO2();
    scdT = scd40.getTemperature();
    scdRh = scd40.getHumidity();
  }
  JsonDocument doc;
  if (scdOk && co2) { doc["co2_ppm"] = co2; doc["temp_c"] = scdT; doc["rh"] = scdRh; }
  else { doc["co2_ppm"] = nullptr; doc["temp_c"] = nullptr; doc["rh"] = nullptr; }
  float lux = bhOk ? lightMeter.readLightLevel() : -1;
  if (lux >= 0) doc["lux"] = lux; else doc["lux"] = nullptr;
  doc["ms"] = millis();
  char buf[192];
  size_t n = serializeJson(doc, buf);
  bool ok = mqtt.publish("moztrap/gateway/env", (const uint8_t *)buf, n, false);
  Serial.printf("%s moztrap/gateway/env %s\n", ok ? "pub" : "PUB FAIL", buf);
}

// High-priority task: ACK every message immediately (node waits only 150 ms), drop duplicates,
// then queue new messages for loop() to publish. Keeps ACKs fast even while a TLS write is in progress.
void ackTask(void *) {
  Rx rx;
  for (;;) {
    if (xQueueReceive(rxQueue, &rx, portMAX_DELAY) != pdTRUE) continue;
    if (rx.m.type != MSG_DATA) continue;
    ensurePeer(rx.mac);
    Msg ack = {};
    ack.type = MSG_ACK;
    ack.seq = rx.m.seq;
    strncpy(ack.node_id, rx.m.node_id, sizeof(ack.node_id) - 1);
    esp_now_send(rx.mac, (const uint8_t *)&ack, sizeof(ack));   // ACK even duplicates
    if (isDuplicate(rx.m)) { Serial.printf("dup seq %lu ignored\n", (unsigned long)rx.m.seq); continue; }
    rx.rx_ms = millis();
    if (xQueueSend(pubQueue, &rx, 0) != pdTRUE) {
      pubDropped++;
      Serial.printf("buffer full (%d), seq %lu dropped (total %lu)\n", PUB_QUEUE_LEN,
                    (unsigned long)rx.m.seq, (unsigned long)pubDropped);
    }
  }
}

void setup() {
  Serial.begin(115200);
  delay(1500);
  rxQueue = xQueueCreate(32, sizeof(Rx));
  pubQueue = xQueueCreate(PUB_QUEUE_LEN, sizeof(Rx));
  initSensors();
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);   // modem sleep makes the gateway miss ESP-NOW packets
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("Wi-Fi connecting");
  while (WiFi.status() != WL_CONNECTED) { delay(300); Serial.print("."); }
  Serial.printf("\nGateway MAC %s  Wi-Fi channel %d  RSSI %d dBm  IP %s\n",
                WiFi.macAddress().c_str(), WiFi.channel(), WiFi.RSSI(), WiFi.localIP().toString().c_str());
  Serial.println("-> put this MAC and channel in node/secrets.h");

  if (esp_now_init() != ESP_OK) { Serial.println("ESP-NOW init failed"); return; }
  esp_now_register_recv_cb(onRecv);
  xTaskCreatePinnedToCore(ackTask, "ack", 4096, nullptr, 5, nullptr, 1);   // above loop() (prio 1)

#ifdef MQTT_CA_CERT
  tls.setCACert(MQTT_CA_CERT);
#else
  tls.setInsecure();
  Serial.println("WARNING: MQTT_CA_CERT not set, server certificate is not verified");
#endif
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setBufferSize(512);
}

void loop() {
  maintainMqtt();

  if (millis() - lastEnv >= ENV_PERIOD_MS) { lastEnv = millis(); if (mqtt.connected()) publishEnv(); }

  // Peek first, remove only after a successful publish: if MQTT is down or the publish fails,
  // the message stays in the buffer and is sent on a later pass (store-and-forward).
  Rx rx;
  for (int sent = 0; sent < PUB_PER_LOOP && mqtt.connected() && xQueuePeek(pubQueue, &rx, 0) == pdTRUE; sent++) {
    char nid[13] = {0};
    memcpy(nid, rx.m.node_id, 12);
    JsonDocument doc;
    doc["node_id"] = nid;
    doc["seq"] = rx.m.seq;
    if (isnan(rx.m.temp_c)) doc["temp_c"] = nullptr; else doc["temp_c"] = rx.m.temp_c;
    if (isnan(rx.m.sound_dbfs)) doc["sound_dbfs"] = nullptr; else doc["sound_dbfs"] = rx.m.sound_dbfs;
    doc["presence"] = rx.m.presence ? 1 : 0;   // LD2410C on the node
    doc["event"] = rx.m.event == EV_DETECT ? "detect" : "telemetry";
    if (rx.m.event == EV_DETECT) doc["confidence"] = rx.m.confidence;
    doc["rx_ms"] = rx.rx_ms;                          // gateway uptime when received
    uint32_t age = millis() - rx.rx_ms;
    if (age > 2000) doc["delay_ms"] = age;            // only on buffered messages: how long it waited
    char buf[256];
    size_t n = serializeJson(doc, buf);
    String topic = String("moztrap/") + nid + (rx.m.event == EV_DETECT ? "/event" : "/status");
    bool ok = mqtt.publish(topic.c_str(), (const uint8_t *)buf, n, false);
    Serial.printf("%s %s %s\n", ok ? "pub" : "PUB FAIL (kept for retry)", topic.c_str(), buf);
    if (!ok) break;                                   // keep it in the buffer; maintainMqtt() reconnects
    xQueueReceive(pubQueue, &rx, 0);                  // sent: now remove it
  }
}
