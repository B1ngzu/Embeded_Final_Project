// Records a few seconds of mic audio on the board, then sends it to the PC as text,
// so we can hear exactly what the model hears. Use with tools/record_wav.py.
//
// Protocol (115200 baud, plain text):
//   PC sends 'r' -> board records SECONDS of audio into PSRAM (nothing is sent meanwhile)
//   -> "REC <n>\n" -> base64 lines (48 bytes of audio each) -> "END\n"
// Text at normal speed is slower than streaming (about 20 s per 5 s clip) but reliable: the
// earlier 921600-baud raw stream kept getting stuck repeating old data on this board.
//
// Processing is the same as node/node.ino: 24-bit sample -> 200 Hz high-pass -> top 16 bits x GAIN.
// Mic wiring as in tests/mic_test: VDD->3V3, GND->GND, L/R->GND, SCK->GPIO4, WS->GPIO5, SD->GPIO6
#include <ESP_I2S.h>
#include "mbedtls/base64.h"

#define I2S_SCK 4
#define I2S_WS  5
#define I2S_SD  6
#define RATE    16000
#define SECONDS 5
#define GAIN    1          // keep equal to GAIN in node/node.ino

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
  hp1.highpass(HPF_HZ, RATE, 0.5412f);   // Butterworth Q values for 4th order
  hp2.highpass(HPF_HZ, RATE, 1.3066f);
}
// -------------------------------------------------------------------------------------------

I2SClass i2s;
static int32_t raw[256];
static int16_t *clip;                       // SECONDS of audio, in PSRAM

// Reads one block from the mic, filters and scales it like node.ino, stores it at dst.
static size_t readBlock(int16_t *dst, size_t room) {
  size_t got = i2s.readBytes((char *)raw, sizeof(raw)) / 4;
  if (got > room) got = room;
  for (size_t i = 0; i < got; i++) {
    float y = hp2.run(hp1.run((float)(raw[i] >> 8)));   // 24-bit sample, rumble removed
    int32_t s = (int32_t)(y / 256.0f) * GAIN;
    if (dst) dst[i] = (int16_t)constrain(s, -32768, 32767);
  }
  return got;
}

void setup() {
  Serial.begin(115200);
  hpfInit();
  i2s.setPins(I2S_SCK, I2S_WS, -1, I2S_SD);
  i2s.begin(I2S_MODE_STD, RATE, I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO, I2S_STD_SLOT_LEFT);
  clip = (int16_t *)ps_malloc(RATE * SECONDS * sizeof(int16_t));
  Serial.println(clip ? "mic_record ready" : "mic_record: no PSRAM");
}

void loop() {
  readBlock(nullptr, 256);            // keep the filter settled while waiting
  if (Serial.read() != 'r' || !clip) return;

  const size_t n = RATE * SECONDS;
  size_t filled = 0;
  while (filled < n) filled += readBlock(clip + filled, n - filled);

  Serial.printf("REC %u\n", (unsigned)n);
  const uint8_t *bytes = (const uint8_t *)clip;
  unsigned char line[80];
  for (size_t off = 0; off < n * 2; off += 48) {
    size_t len = min((size_t)48, n * 2 - off), olen = 0;
    mbedtls_base64_encode(line, sizeof(line), &olen, bytes + off, len);
    Serial.write(line, olen);
    Serial.write('\n');
  }
  Serial.println("END");
  while (Serial.available()) Serial.read();   // drop extra requests that arrived meanwhile
}
