// MozTrap sensor node (ESP32-S3)
// Listens with an INMP441 mic and runs the Edge Impulse mosquito model on the board (E7).
// Four FreeRTOS tasks (E1):
//   audio     prio 4  I2S mic -> stream buffer. Highest: a missed sample is gone for good.
//   control   prio 3  flap servo, fan, heater + safety cut-offs. Above inference so a 40 C heater
//                     cut-off or a flap timeout never waits behind a model run.
//   inference prio 2  every 500 ms, model on the last 1 s of audio -> detection event + queue.
//   comms     prio 1  ESP-NOW to the gateway: detections right away, telemetry every 2 s,
//                     ACK + retry up to 3 times (E4). Lowest: a message sent 100 ms late is harmless.
// Tasks talk through a stream buffer (audio), a queue (detections -> comms), an event group
// (listen / mosquito bits between inference and control) and a mutex (Serial).
// Fan TACH pulses are counted in an ISR (E2); the control task turns them into RPM.
// LD2410C presence (OUT pin) also changes through an ISR (E2); the control task logs each change.
// Serial output goes through logLine(), guarded by a mutex, so lines from different tasks never mix.
// Temperature = DS18B20 probe on GPIO7 (non-blocking conversion), read by the control task.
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
#include <soc/gpio_reg.h>
#include "msg.h"
#include "secrets.h"

#define DETECT_THRESHOLD   0.8f    // model score that counts as "mosquito"
#define DETECT_IN_A_ROW    4       // windows in a row above the threshold (~2 s of steady buzz) -> detection; 2 let speech through
#define DETECT_COOLDOWN_MS 10000   // one detection per 10 s (later: the fan's 10 s suction run)
#define TELEMETRY_MS       2000
#define GAIN               1       // raise to 4 or 8 if mosquito sounds score low on the real mic
#define LOG_INFERENCE      0       // 1 = also print every model run (every 0.5 s), for tuning the threshold;
                                   // 0 = one summary line every 2 s + event lines only

// ---- actuators (team pin map) --- check every line marked CHECK when the hardware is wired ----
#define FAN_PWM_PIN        15
#define FAN_TACH_PIN       16      // open-collector, 2 pulses per turn; 4.7k pull-up to 3V3 (never 5V)
#define SERVO_PIN          17      // MG996R signal; servo power from the 5 V buck, not from the board
#define HEATER_PIN         18      // IRLZ44N gate (4.7k gate-to-GND keeps it off while booting)
#define FAN_PWM_HZ         25000   // standard for 4-pin PC fans
#define FAN_PWM_INVERTED   1       // CHECK: 1 = PWM pin driven through a transistor (it pulls the fan's
                                   //        own 5 V line low, so the logic flips); 0 = wired directly
#define FAN_DUTY_LISTEN    0       // % while listening: off is quietest for the mic
#define FAN_DUTY_SUCK      100     // % while sucking a mosquito in
#define FAN_MIN_RPM        300     // below this while sucking = stalled or blocked (logged)
#define SERVO_CLOSED_US    500     // 0 deg: closed flap (7 Dec)
#define SERVO_OPEN_US      2500    // 180 deg: open flap
#define SERVO_MOVE_MS      800     // time the MG996R needs to swing the flap and settle before the fan switches
#define SUCK_MS            10000   // fan at full speed for 10 s per detection
#define QUIET_MS           4000    // wait for the fan to coast to a stop before listening (its noise scored 0.70)
#define HEATER_ON_BELOW_C  69.0f   // lure: keep the film at 69-71 C (on/off with a 2 C band; raised from 35-37 on 7 Dec)
#define HEATER_OFF_ABOVE_C 71.0f
#define HEATER_MAX_C       80.0f   // safety cut-off (M7): probe tape and jumper insulation are good to ~80 C
#define LURE_DEFAULT_ON    1       // heater lure on at boot; later the gateway's "lure" command sets it

// ---- LD2410C 24 GHz presence radar (moved from the gateway on 6 Dec: it needs 5 V, which lives on this board)
#define LD_OUT_PIN         8       // OUT: HIGH = person in range (breathing counts too). VCC from the 5 V rail, never 3V3
                                   // UART TX/RX are wired to GPIO9/10 for tests/ld2410_test (distances) but not used here

static uint32_t seq = 0, sentOk = 0, sentFail = 0;
static volatile uint32_t lastAck = 0;
static uint8_t channel = ESPNOW_CHANNEL;   // follows the gateway's Wi-Fi channel
static int lostInRow = 0;

static StreamBufferHandle_t audioStream;   // audio task -> inference task (raw 16-bit PCM)
static QueueHandle_t detections;           // inference task -> comms task (confidence of each detection)
static volatile float soundDbfs = NAN;     // written by audio task, read by comms task
static volatile uint32_t samplesDropped = 0;
static SemaphoreHandle_t logLock;          // one task prints at a time
static EventGroupHandle_t trapEvents;      // between inference and control:
#define BIT_LISTEN   (1 << 0)              //   set by control  = fan is quiet, detections count
#define BIT_MOSQUITO (1 << 1)              //   set by inference = mosquito detected, control acts
static volatile float heaterC = NAN;       // written by control task, read by comms task
static volatile bool lureOn = LURE_DEFAULT_ON;
static volatile float scoreLast = NAN;     // inference task -> 2 s summary line (comms task)
static volatile float scoreMax = 0;        //   highest score since the last summary, so a short spike shows
static volatile bool heaterIsOn = false;   // control task -> summary line
static volatile int fanRpm = 0;
static volatile bool presence = false;     // LD2410C OUT, kept by the control task -> summary line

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

// Returns last conversion result and starts the next one (12-bit needs ~750 ms; called every 1 s).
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
    scoreLast = mosq;
    if (mosq > scoreMax) scoreMax = mosq;
    if (LOG_INFERENCE) logLine("mosquito %.2f  dsp %d ms  nn %d ms\n", mosq, result.timing.dsp, result.timing.classification);

    // The model keeps running while the fan is loud (so its 1 s window stays in step),
    // but those scores are fan noise and must not count.
    if (!(xEventGroupGetBits(trapEvents) & BIT_LISTEN)) { inARow = 0; continue; }
    inARow = mosq > DETECT_THRESHOLD ? inARow + 1 : 0;

    bool cooled = !detectedOnce || millis() - lastDetect >= DETECT_COOLDOWN_MS;
    if (inARow >= DETECT_IN_A_ROW && cooled) {
      detectedOnce = true;
      lastDetect = millis();
      inARow = 0;
      logLine(">>> MOSQUITO detected (%.2f)\n", mosq);
      xEventGroupSetBits(trapEvents, BIT_MOSQUITO);   // control task: open the flap, run the fan
      xQueueSend(detections, &mosq, 0);               // comms task: tell the gateway
    }
  }
}

// ---------------------------------------------------------------- control task
// One detection = open flap -> fan full for SUCK_MS -> close flap -> fan off -> wait QUIET_MS -> listen.
// The flap closes while the fan still runs, so the mosquito is held in the catch chamber.
// BIT_LISTEN is cleared for the whole cycle: the fan is far louder than a mosquito.
static volatile uint32_t tachPulses = 0;
// E2: fan TACH, 2 falling edges per turn. A real pulse stays LOW for milliseconds; crosstalk from the I2S
// clock and PWM wires is a spike that is HIGH again by the time this runs, so the pin must still read LOW.
// ~3000 rpm max = a pulse every 10 ms, so edges under 2 ms apart are noise too.
static volatile uint32_t lastTachUs = 0;
void IRAM_ATTR onTach() {
  if (REG_READ(GPIO_IN_REG) & (1UL << FAN_TACH_PIN)) return;
  uint32_t t = micros();
  if (t - lastTachUs > 2000) { tachPulses++; lastTachUs = t; }
}
static volatile bool presenceEdge = true;   // true at boot so the first level is read once
void IRAM_ATTR onPresence() { presenceEdge = true; }   // E2: LD2410C OUT changed; the task reads the level

// 8-bit LEDC takes 0..256; 256 holds the pin HIGH with no edges. Using 255 as "full" left a short pulse
// every period: the fan read it as a little PWM and kept turning, and the edges coupled into TACH as fake rpm.
static void fanSet(int pct) {
  uint32_t d = constrain(pct, 0, 100) * 256 / 100;
  ledcWrite(FAN_PWM_PIN, FAN_PWM_INVERTED ? 256 - d : d);
}
static void servoSet(uint32_t us) { ledcWrite(SERVO_PIN, us * 16384 / 20000); }   // 50 Hz, 14-bit
static void heaterSet(bool on) { digitalWrite(HEATER_PIN, on ? HIGH : LOW); }

enum TrapState { LISTENING, OPENING, SUCKING, CLOSING, SETTLING };
static const char *stateName[] = {"LISTENING", "OPENING", "SUCKING", "CLOSING", "SETTLING"};
static volatile TrapState trapNow = LISTENING;   // control task -> summary line

void controlTask(void *) {
  TrapState st = LISTENING;
  uint32_t since = millis(), lastSecond = millis(), lastPulses = tachPulses;
  bool heaterOn = false, stallLogged = false;
  int rpm = 0;
  auto go = [&](TrapState s) { st = s; trapNow = s; since = millis(); logLine("trap -> %s\n", stateName[s]); };
  xEventGroupSetBits(trapEvents, BIT_LISTEN);

  for (;;) {
    // Wakes at once on a detection, otherwise every 100 ms to step the timers.
    EventBits_t bits = xEventGroupWaitBits(trapEvents, BIT_MOSQUITO, pdTRUE, pdFALSE, pdMS_TO_TICKS(100));
    uint32_t now = millis();

    // LD2410C: the ISR only flags a change; the level is read here, at most 100 ms later.
    if (presenceEdge) {
      presenceEdge = false;
      bool p = digitalRead(LD_OUT_PIN);
      if (p != presence) { presence = p; logLine("person %s\n", p ? "IN RANGE" : "gone"); }
    }

    if (now - lastSecond >= 1000) {
      lastSecond = now;
      uint32_t p = tachPulses;
      rpm = (p - lastPulses) * 30;   // pulses per second x 60 / 2
      lastPulses = p;
      fanRpm = rpm;

      // Heater lure: on/off with a band, off whenever the reading is missing or too hot.
      float t = readTempC();
      heaterC = t;
      bool want = heaterOn ? t < HEATER_OFF_ABOVE_C : t < HEATER_ON_BELOW_C;
      if (isnan(t) || t >= HEATER_MAX_C || !lureOn) want = false;
      if (want != heaterOn) {
        heaterOn = want;
        heaterSet(heaterOn);
        heaterIsOn = heaterOn;
        logLine("heater %s (%.1f C)\n", heaterOn ? "ON" : "OFF", t);
      }
    }

    switch (st) {
      case LISTENING:
        if (bits & BIT_MOSQUITO) {
          xEventGroupClearBits(trapEvents, BIT_LISTEN);
          servoSet(SERVO_OPEN_US);
          go(OPENING);
        }
        break;
      case OPENING:
        if (now - since >= SERVO_MOVE_MS) { fanSet(FAN_DUTY_SUCK); stallLogged = false; go(SUCKING); }
        break;
      case SUCKING:
        if (!stallLogged && now - since >= 6000 && rpm < FAN_MIN_RPM) {   // fan had 6 s to spin up (it reaches ~800 rpm at 3 s)
          stallLogged = true;
          logLine("fan stall? %d rpm\n", rpm);
        }
        if (now - since >= SUCK_MS) { servoSet(SERVO_CLOSED_US); go(CLOSING); }
        break;
      case CLOSING:
        if (now - since >= SERVO_MOVE_MS) { fanSet(FAN_DUTY_LISTEN); go(SETTLING); }
        break;
      case SETTLING:
        if (now - since >= QUIET_MS) { xEventGroupSetBits(trapEvents, BIT_LISTEN); go(LISTENING); }
        break;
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
  m.presence = presence ? 1 : 0;   // LD2410C OUT, shown on the dashboard via the gateway
  bool ok = sendWithRetry(m);
  ok ? sentOk++ : sentFail++;
  lostInRow = ok ? 0 : lostInRow + 1;
  if (event == EV_DETECT) {
    logLine("    detection sent to gateway: seq %lu %s\n", (unsigned long)m.seq, ok ? "ACK" : "LOST");
  } else {
    // The 2 s summary line. Scores only mean something while listening (fan quiet).
    char score[24];
    if (trapNow == LISTENING) snprintf(score, sizeof(score), "mosq %.2f (max %.2f)", scoreLast, scoreMax);
    else snprintf(score, sizeof(score), "mosq -- (paused)");
    scoreMax = 0;
    logLine("[%7.1fs] %-9s  %-20s  %6.1f dBFS  %4.1f C  heater %-3s  fan %4d rpm  person %-3s  gw %-4s %lu/%lu  drop %lu\n",
            millis() / 1000.0f, stateName[trapNow], score, m.sound_dbfs, m.temp_c, heaterIsOn ? "ON" : "OFF",
            fanRpm, presence ? "YES" : "no", ok ? "ACK" : "LOST", (unsigned long)sentOk, (unsigned long)m.seq,
            (unsigned long)samplesDropped);
  }
  if (lostInRow >= 5) { lostInRow = 0; setChannel(channel % 13 + 1); }
}

void commsTask(void *) {
  uint32_t nextTelemetry = millis();
  for (;;) {
    int32_t left = (int32_t)(nextTelemetry - millis());
    float conf;
    if (xQueueReceive(detections, &conf, left > 0 ? pdMS_TO_TICKS(left) : 0) == pdTRUE) {
      sendMsg(EV_DETECT, conf, heaterC);   // detection goes out right away
    } else {
      sendMsg(EV_TELEMETRY, 0, heaterC);
      nextTelemetry = millis() + TELEMETRY_MS;
    }
  }
}

void setup() {
  // Actuators to a safe state before anything else: heater off, fan off.
  // The fan MOSFET is off until GPIO15 drives it, and the fan reads an undriven PWM line as 100%,
  // so every millisecond before fanSet(0) is a full-speed spin.
  pinMode(HEATER_PIN, OUTPUT);
  heaterSet(false);
  ledcAttach(FAN_PWM_PIN, FAN_PWM_HZ, 8);
  fanSet(0);
  Serial.begin(115200);
  delay(1500);
  logLock = xSemaphoreCreateMutex();   // before anything calls logLine()
  trapEvents = xEventGroupCreate();
  ledcAttach(SERVO_PIN, 50, 14);
  servoSet(SERVO_CLOSED_US);
  pinMode(FAN_TACH_PIN, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(FAN_TACH_PIN), onTach, FALLING);
  pinMode(LD_OUT_PIN, INPUT_PULLDOWN);   // reads "no" if the radar is unpowered instead of floating
  attachInterrupt(digitalPinToInterrupt(LD_OUT_PIN), onPresence, CHANGE);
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

  // Audio and inference share core 1; Wi-Fi/ESP-NOW live on core 0 with control and comms.
  if (micOk) {
    xTaskCreatePinnedToCore(audioTask, "audio", 4096, nullptr, 4, nullptr, 1);
    xTaskCreatePinnedToCore(inferenceTask, "inference", 16384, nullptr, 2, nullptr, 1);
  }
  xTaskCreatePinnedToCore(controlTask, "control", 4096, nullptr, 3, nullptr, 0);   // heater safety runs even without a mic
  xTaskCreatePinnedToCore(commsTask, "comms", 4096, nullptr, 1, nullptr, 0);
}

// Manual servo test from Serial Monitor (115200, line ending "Newline"); all trap work happens in the tasks above.
//   o / c     -> open / closed position used by the trap
//   0-180     -> that angle (deg),  500-2500 -> that pulse (us)
// The next trap cycle still opens and closes the flap by itself.
void loop() {
  if (Serial.available()) {
    String s = Serial.readStringUntil('\n');
    s.trim();
    long us = -1;
    if (s == "o") us = SERVO_OPEN_US;
    else if (s == "c") us = SERVO_CLOSED_US;
    else if (s.length() && isDigit(s[0])) {
      long v = s.toInt();
      us = v <= 180 ? 500 + v * 2000 / 180 : v;
    }
    if (us >= 0) {
      us = constrain(us, 500, 2500);
      servoSet(us);
      logLine("manual servo %ld us (~%ld deg)\n", us, (us - 500) * 180 / 2000);
    }
  }
  delay(50);
}