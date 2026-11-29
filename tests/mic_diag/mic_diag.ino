// Mic check: prints the mic level 4 times per second, before and after the 200 Hz high-pass
// that node.ino uses. Talk or clap near the mic and watch both columns.
//   raw  = what the mic gives (air-con / fan rumble included)
//   hpf  = what the model gets (rumble below ~150 Hz removed)
// Wiring: VDD->3V3, GND->GND, L/R->GND, SCK->GPIO4, WS->GPIO5, SD->GPIO6
#include <ESP_I2S.h>

#define RATE 16000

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
static int32_t buf[500];

static float dbfs(double sq, uint32_t n) {
  double rms = sqrt(sq / n);
  return rms < 1 ? -140 : 20 * log10(rms / 8388608.0);
}

void setup() {
  Serial.begin(115200);
  delay(1500);
  hpfInit();
  i2s.setPins(4, 5, -1, 6);
  bool ok = i2s.begin(I2S_MODE_STD, RATE, I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO, I2S_STD_SLOT_LEFT);
  Serial.printf("I2S %s\n", ok ? "ok" : "FAILED");
}

void loop() {
  double sum = 0, sqRaw = 0, sqHpf = 0;
  uint32_t n = 0;
  while (n < 4000) {                                   // 0.25 s
    size_t got = i2s.readBytes((char *)buf, sizeof(buf)) / 4;
    for (size_t i = 0; i < got; i++) {
      float x = (float)(buf[i] >> 8);                  // 24-bit sample
      float y = hp2.run(hp1.run(x));
      sum += x;
      sqRaw += (double)x * x;
      sqHpf += (double)y * y;
    }
    n += got;
  }
  double mean = sum / n;
  Serial.printf("raw: %6.1f dBFS   hpf: %6.1f dBFS\n", dbfs(sqRaw - n * mean * mean, n), dbfs(sqHpf, n));
}
