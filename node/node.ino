// MozTrap sensor node (ESP32-S3)
// Sends a message to the gateway every 2 s over ESP-NOW and waits for an ACK with the same seq;
// retries up to 3 times (E4). Temperature = DS18B20 probe on GPIO7 (non-blocking conversion).
// Sound level = INMP441 I2S mic (RMS dBFS), later the input of the TinyML mosquito classifier.
#include <WiFi.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <ESP_I2S.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include "msg.h"
#include "secrets.h"

static uint32_t seq = 0, sentOk = 0, sentFail = 0;
static volatile uint32_t lastAck = 0;
static uint8_t channel = ESPNOW_CHANNEL;   // follows the gateway's Wi-Fi channel
static int lostInRow = 0;

// Gateway's channel = its router/hotspot channel, which can change. After 5 lost messages in a row,
// hop to the next channel (1..13) until ACKs come back.
void setChannel(uint8_t ch) {
  channel = ch;
  esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE);
  Serial.printf("ESP-NOW channel -> %d\n", channel);
}

#define DS18B20_PIN 7
OneWire oneWire(DS18B20_PIN);
DallasTemperature ds(&oneWire);

// INMP441 I2S mic: SCK->GPIO4, WS->GPIO5, SD->GPIO6, L/R->GND (left slot), VDD->3V3
#define I2S_SCK 4
#define I2S_WS  5
#define I2S_SD  6
#define MIC_RATE 16000
I2SClass i2s;
static bool micOk = false;

// Reads 512 samples (~32 ms) and returns RMS level in dBFS (24-bit full scale).
float readSoundDbfs() {
  if (!micOk) return NAN;
  static int32_t buf[512];
  size_t bytes = i2s.readBytes((char *)buf, sizeof(buf));
  int n = bytes / 4;
  if (n == 0) return NAN;
  double mean = 0;
  for (int i = 0; i < n; i++) mean += (buf[i] >> 8);        // 24-bit sample in top bits
  mean /= n;
  double acc = 0;
  for (int i = 0; i < n; i++) { double v = (buf[i] >> 8) - mean; acc += v * v; }   // remove DC
  double rms = sqrt(acc / n);
  if (rms < 1) return -120.0f;                                // all zeros: check wiring / L/R pin
  return 20.0f * log10(rms / 8388608.0);
}

// Returns last conversion result and starts the next one (12-bit needs ~750 ms; loop period is 2 s).
float readTempC() {
  float t = ds.getTempCByIndex(0);
  ds.requestTemperatures();
  if (t == DEVICE_DISCONNECTED_C || t == 85.0f) return NAN;   // 85 = power-on value, not a reading
  return t;
}

#if ESP_ARDUINO_VERSION_MAJOR >= 3
void onRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
#else
void onRecv(const uint8_t *mac, const uint8_t *data, int len) {
#endif
  if (len == sizeof(Msg)) {
    const Msg *m = (const Msg *)data;
    if (m->type == MSG_ACK) lastAck = m->seq;
  }
}

bool sendWithRetry(Msg &m) {
  for (int attempt = 1; attempt <= 3; attempt++) {
    esp_now_send(GATEWAY_MAC, (const uint8_t *)&m, sizeof(m));
    uint32_t t0 = millis();
    while (millis() - t0 < 250) {
      if (lastAck == m.seq) return true;
      delay(5);
    }
    Serial.printf("  no ACK for seq %lu (attempt %d)\n", (unsigned long)m.seq, attempt);
  }
  return false;
}

void setup() {
  Serial.begin(115200);
  delay(1500);
  ds.begin();
  ds.setWaitForConversion(false);
  Serial.printf("DS18B20 found: %d\n", ds.getDeviceCount());
  i2s.setPins(I2S_SCK, I2S_WS, -1, I2S_SD);
  micOk = i2s.begin(I2S_MODE_STD, MIC_RATE, I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO, I2S_STD_SLOT_LEFT);
  Serial.printf("INMP441 I2S %s\n", micOk ? "ok" : "FAILED");
  ds.requestTemperatures();
  WiFi.mode(WIFI_STA);
  setChannel(ESPNOW_CHANNEL);
  Serial.printf("Node %s  MAC %s\n", NODE_ID, WiFi.macAddress().c_str());
  if (esp_now_init() != ESP_OK) { Serial.println("ESP-NOW init failed"); return; }
  esp_now_register_recv_cb(onRecv);
  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, GATEWAY_MAC, 6);
  peer.channel = 0;   // 0 = whatever channel the radio is on now (lets us hop)
  peer.encrypt = false;
  esp_now_add_peer(&peer);
}

void loop() {
  Msg m = {};
  m.type = MSG_DATA;
  m.event = EV_TELEMETRY;
  m.seq = ++seq;
  strncpy(m.node_id, NODE_ID, sizeof(m.node_id) - 1);
  m.temp_c = readTempC();   // NaN -> gateway publishes null
  m.confidence = 0;
  m.sound_dbfs = readSoundDbfs();
  bool ok = sendWithRetry(m);
  ok ? sentOk++ : sentFail++;
  lostInRow = ok ? 0 : lostInRow + 1;
  Serial.printf("seq %lu  temp %.1f C  sound %.1f dBFS  %s  (ok %lu / fail %lu)\n", (unsigned long)m.seq, m.temp_c, m.sound_dbfs,
                ok ? "ACK" : "LOST", (unsigned long)sentOk, (unsigned long)sentFail);
  if (lostInRow >= 5) { lostInRow = 0; setChannel(channel % 13 + 1); }
  delay(2000);
}
