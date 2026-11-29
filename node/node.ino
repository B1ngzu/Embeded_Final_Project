// MozTrap sensor node (ESP32-S3)
// Listens with an INMP441 mic and runs the Edge Impulse mosquito model on the board (E7).
// Three FreeRTOS tasks (E1):
//   audio     prio 4  I2S mic -> stream buffer. Highest: a missed sample is gone for good.
//   inference prio 2  every 500 ms, model on the last 1 s of audio -> detections queue.
//   comms     prio 1  ESP-NOW to the gateway: detections right away, telemetry every 2 s,
//                     ACK + retry up to 3 times (E4). Lowest: a message sent 100 ms late is harmless.
// Serial output goes through logLine(), guarded by a mutex, so lines from different tasks never mix.
// Temperature = DS18B20 probe on GPIO7 (non-blocking conversion).
//
// build_opt.h (next to this file) turns OFF ESP-NN, Edge Impulse's ESP32-S3 speed-up. With it ON,
// the model answered Mosquito 1.00 for everything, even pure silence (tests/ei_selftest, 25 Nov).
// The ESP32 Arduino core passes build_opt.h to every file it compiles, the model library included.
#define EI_CLASSIFIER_SLICES_PER_MODEL_WINDOW 2   // 1 s model window / 2 = run every 500 ms
#include <MozTrap_inferencing.h>
#include <WiFi.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <ESP_I2S.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <freertos/stream_buffer.h>
#include "msg.h"
#include "secrets.h"

#define DETECT_THRESHOLD   0.8f    // model score that counts as "mosquito"
#define DETECT_IN_A_ROW    2       // windows in a row above the threshold -> detection
#define DETECT_COOLDOWN_MS 10000   // one detection per 10 s (later: the fan's 10 s suction run)
#define TELEMETRY_MS       2000
#define GAIN               1       // raise to 4 or 8 if mosquito sounds score low on the real mic

static uint32_t seq = 0, sentOk = 0, sentFail = 0;
static volatile uint32_t lastAck = 0;
static uint8_t channel = ESPNOW_CHANNEL;   // follows the gateway's Wi-Fi channel
static int lostInRow = 0;

static StreamBufferHandle_t audioStream;   // audio task -> inference task (raw 16-bit PCM)
static QueueHandle_t detections;           // inference task -> comms task (confidence of each detection)
static volatile float soundDbfs = NAN;     // written by audio task, read by comms task
static volatile uint32_t samplesDropped = 0;
static SemaphoreHandle_t logLock;          // one task prints at a time

// printf to Serial, one whole line at a time.
void logLine(const char *fmt, ...) {
  char buf[200];
  va_list args;
  va_start(args, fmt);
  vsnprintf(buf, sizeof(buf), fmt, args);
  va_end(args);
  xSemaphoreTake(logLock, portMAX_DELAY);
  Serial.print(buf);
  xSemaphoreGive(logLock);
}

// Gateway's channel = its router/hotspot channel, which can change. After 5 lost messages in a row,
// hop to the next channel (1..13) until ACKs come back.
void setChannel(uint8_t ch) {
  channel = ch;
  esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE);
  logLine("ESP-NOW channel -> %d\n", channel);
}

#define DS18B20_PIN 7
OneWire oneWire(DS18B20_PIN);
DallasTemperature ds(&oneWire);

// INMP441 I2S mic: SCK->GPIO4, WS->GPIO5, SD->GPIO6, L/R->GND (left slot), VDD->3V3
#define I2S_SCK 4
#define I2S_WS  5
#define I2S_SD  6
I2SClass i2s;
static bool micOk = false;

// Returns last conversion result and starts the next one (12-bit needs ~750 ms; called every 2 s).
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
    logLine("  no ACK for seq %lu (attempt %d)\n", (unsigned long)m.seq, attempt);
  }
  return false;
}

// ---- 200 Hz high-pass (keep identical in node.ino, ei_test, mic_record) -------------------
// 4th-order Butterworth = two biquads in a row. Cuts air-con / fan rumble (mostly below 100 Hz)
// by 30-50 dB; the mosquito wingbeat at 350-800 Hz passes unchanged. Also removes the mic's DC.
#define HPF_HZ 200
struct Biquad {
  float b0, b1, b2, a1, a2, z1 = 0, z2 = 0;
  void highpass(float fc, float fs, float q) {
    float w = 2 * PI * fc / fs, c = cosf(w), al = sinf(w) / (2 * q), a0 = 1 + al;
    b0 = (1 + c) / 2 / a0; b1 = -(1 + c) / a0; b2 = b0; a1 = -2 * c / a0; a2 = (1 - al) / a0;
  }
  float run(float x) {
    float y = b0 * x + z1;
    z1 = b1 * x - a1 * y + z2;
    z2 = b2 * x - a2 * y;
    return y;
  }
};
static Biquad hp1, hp2;
static void hpfInit() {
  hp1.highpass(HPF_HZ, EI_CLASSIFIER_FREQUENCY, 0.5412f);   // Butterworth Q values for 4th order
  hp2.highpass(HPF_HZ, EI_CLASSIFIER_FREQUENCY, 1.3066f);
}
// -------------------------------------------------------------------------------------------

// ---------------------------------------------------------------- audio task
// Reads the mic nonstop and pushes 16-bit samples into the stream buffer.
// Same processing as tests/ei_test: 24-bit sample -> 200 Hz high-pass -> top 16 bits x GAIN.
void audioTask(void *) {
  static int32_t raw[256];
  static int16_t pcm[256];
  double acc = 0;               // for the dBFS level shown on the dashboard
  uint32_t n = 0;
  for (;;) {
    size_t got = i2s.readBytes((char *)raw, sizeof(raw)) / 4;
    if (got == 0) { vTaskDelay(pdMS_TO_TICKS(10)); continue; }
    for (size_t i = 0; i < got; i++) {
      float y = hp2.run(hp1.run((float)(raw[i] >> 8)));   // 24-bit sample, rumble removed
      acc += (double)y * y;
      n++;
      int32_t s = (int32_t)(y / 256.0f) * GAIN;
      pcm[i] = (int16_t)constrain(s, -32768, 32767);
    }
    size_t bytes = got * sizeof(int16_t);
    if (xStreamBufferSend(audioStream, pcm, bytes, 0) < bytes) samplesDropped += got;   // inference fell behind
    if (n >= 8000) {   // refresh the level every 0.5 s
      double rms = sqrt(acc / n);
      soundDbfs = rms < 1 ? -120.0f : 20.0f * log10(rms / 8388608.0);
      acc = 0;
      n = 0;
    }
  }
}

// ---------------------------------------------------------------- inference task
static int16_t slice[EI_CLASSIFIER_SLICE_SIZE];   // 0.5 s of new audio per model run

static int getSlice(size_t offset, size_t length, float *out) {
  numpy::int16_to_float(&slice[offset], out, length);
  return 0;
}

// Index of the "Mosquito" label, so a retrained model with a different label order still works.
static int mosquitoIndex() {
  for (int i = 0; i < EI_CLASSIFIER_LABEL_COUNT; i++)
    if (strcmp(ei_classifier_inferencing_categories[i], "Mosquito") == 0) return i;
  return 0;
}

void inferenceTask(void *) {
  const int mi = mosquitoIndex();
  int inARow = 0;
  uint32_t lastDetect = 0;
  bool detectedOnce = false;
  run_classifier_init();
  for (;;) {
    // Wait for a full slice; the model keeps the previous slice, so each run sees the last 1 s.
    size_t want = sizeof(slice), got = 0;
    while (got < want) got += xStreamBufferReceive(audioStream, (uint8_t *)slice + got, want - got, portMAX_DELAY);

    signal_t signal;
    signal.total_length = EI_CLASSIFIER_SLICE_SIZE;
    signal.get_data = &getSlice;
    ei_impulse_result_t result = {0};
    if (run_classifier_continuous(&signal, &result, false) != EI_IMPULSE_OK) continue;

    float mosq = result.classification[mi].value;
    inARow = mosq > DETECT_THRESHOLD ? inARow + 1 : 0;
    logLine("mosquito %.2f  dsp %d ms  nn %d ms\n", mosq, result.timing.dsp, result.timing.classification);

    bool cooled = !detectedOnce || millis() - lastDetect >= DETECT_COOLDOWN_MS;
    if (inARow >= DETECT_IN_A_ROW && cooled) {
      detectedOnce = true;
      lastDetect = millis();
      inARow = 0;
      logLine(">>> MOSQUITO detected (%.2f)\n", mosq);
      xQueueSend(detections, &mosq, 0);
    }
  }
}

// ---------------------------------------------------------------- comms task
void sendMsg(uint8_t event, float confidence, float tempC) {
  Msg m = {};
  m.type = MSG_DATA;
  m.event = event;
  m.seq = ++seq;
  strncpy(m.node_id, NODE_ID, sizeof(m.node_id) - 1);
  m.temp_c = tempC;          // NaN -> gateway publishes null
  m.confidence = confidence;
  m.sound_dbfs = soundDbfs;
  bool ok = sendWithRetry(m);
  ok ? sentOk++ : sentFail++;
  lostInRow = ok ? 0 : lostInRow + 1;
  logLine("seq %lu  %s  temp %.1f C  sound %.1f dBFS  %s  (ok %lu / fail %lu, audio dropped %lu)\n",
                (unsigned long)m.seq, event == EV_DETECT ? "DETECT" : "telemetry", m.temp_c, m.sound_dbfs,
                ok ? "ACK" : "LOST", (unsigned long)sentOk, (unsigned long)sentFail, (unsigned long)samplesDropped);
  if (lostInRow >= 5) { lostInRow = 0; setChannel(channel % 13 + 1); }
}

void commsTask(void *) {
  float tempC = NAN;
  uint32_t nextTelemetry = millis();
  for (;;) {
    int32_t left = (int32_t)(nextTelemetry - millis());
    float conf;
    if (xQueueReceive(detections, &conf, left > 0 ? pdMS_TO_TICKS(left) : 0) == pdTRUE) {
      sendMsg(EV_DETECT, conf, tempC);   // detection goes out right away
    } else {
      tempC = readTempC();
      sendMsg(EV_TELEMETRY, 0, tempC);
      nextTelemetry = millis() + TELEMETRY_MS;
    }
  }
}

void setup() {
  Serial.begin(115200);
  delay(1500);
  logLock = xSemaphoreCreateMutex();   // before anything calls logLine()
  hpfInit();                           // before the audio task starts
  ds.begin();
  ds.setWaitForConversion(false);
  Serial.printf("DS18B20 found: %d\n", ds.getDeviceCount());
  ds.requestTemperatures();
  i2s.setPins(I2S_SCK, I2S_WS, -1, I2S_SD);
  micOk = i2s.begin(I2S_MODE_STD, EI_CLASSIFIER_FREQUENCY, I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO, I2S_STD_SLOT_LEFT);
  Serial.printf("INMP441 I2S %s\n", micOk ? "ok" : "FAILED");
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

  audioStream = xStreamBufferCreate(2 * sizeof(slice), 1);   // room for 1 s if inference runs late
  detections = xQueueCreate(4, sizeof(float));

  // Audio and inference share core 1; Wi-Fi/ESP-NOW live on core 0 with the comms task.
  if (micOk) {
    xTaskCreatePinnedToCore(audioTask, "audio", 4096, nullptr, 4, nullptr, 1);
    xTaskCreatePinnedToCore(inferenceTask, "inference", 16384, nullptr, 2, nullptr, 1);
  }
  xTaskCreatePinnedToCore(commsTask, "comms", 4096, nullptr, 1, nullptr, 0);
}

void loop() {
  vTaskDelete(nullptr);   // all work happens in the tasks above
}