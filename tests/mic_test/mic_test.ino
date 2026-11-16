// INMP441 quick test (no Wi-Fi / gateway needed)
// Wiring: VDD->3V3, GND->GND, L/R->GND, SCK->GPIO4, WS->GPIO5, SD->GPIO6
// Prints sound level (dBFS) 5x per second. Quiet room ~ -60..-50, talking/clapping ~ -40..-20.
#include <ESP_I2S.h>
#define I2S_SCK 4
#define I2S_WS  5
#define I2S_SD  6
I2SClass i2s;

void setup() {
  Serial.begin(115200);
  delay(1500);
  i2s.setPins(I2S_SCK, I2S_WS, -1, I2S_SD);
  bool ok = i2s.begin(I2S_MODE_STD, 16000, I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO, I2S_STD_SLOT_LEFT);
  Serial.printf("INMP441 I2S %s\n", ok ? "ok" : "FAILED");
}

void loop() {
  static int32_t buf[512];
  size_t n = i2s.readBytes((char *)buf, sizeof(buf)) / 4;
  if (n == 0) { Serial.println("no data"); delay(200); return; }
  double mean = 0, acc = 0;
  int32_t peak = 0;
  for (size_t i = 0; i < n; i++) mean += (buf[i] >> 8);
  mean /= n;
  for (size_t i = 0; i < n; i++) {
    double v = (buf[i] >> 8) - mean;
    acc += v * v;
    if (abs((int32_t)v) > peak) peak = abs((int32_t)v);
  }
  double rms = sqrt(acc / n);
  float db = rms < 1 ? -120.0f : 20.0f * log10(rms / 8388608.0);
  Serial.printf("dBFS:%.1f\tpeak:%ld\n", db, (long)peak);   // Serial Plotter friendly
  delay(200);
}
