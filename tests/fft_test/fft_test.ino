// FFT baseline: ตรวจหาเสียงยุงจากความถี่ (ยังไม่มีโมเดล AI)
// ใช้เทียบผลกับโมเดล Edge Impulse ทีหลัง และใช้ดูว่าเสียงรบกวนพื้นหลังอยู่ความถี่ไหน
//
// สายไมค์เหมือน tests/mic_test: VDD->3V3, GND->GND, L/R->GND, SCK->GPIO4, WS->GPIO5, SD->GPIO6
// ต้องลงไลบรารี arduinoFFT (2.x) ก่อน
//
// กฎตรวจจับ (ตามแผนทีม): พลังงานช่วง 350–800 Hz มากกว่า 40% ของทั้งหมด
// และความถี่ที่ดังที่สุดอยู่ในช่วงนั้น ติดกัน 3 เฟรม -> DETECT
// หมายเหตุ: นี่คือ threshold ตายตัว ไม่นับเป็น AI ตามโจทย์ ใช้เป็น baseline เท่านั้น
#include <ESP_I2S.h>
#include <arduinoFFT.h>

#define I2S_SCK 4
#define I2S_WS  5
#define I2S_SD  6

#define SAMPLE_RATE 16000
#define N           1024        // 64 ms ต่อเฟรม, ความละเอียด 16000/1024 = 15.6 Hz ต่อช่อง

#define BAND_LO_HZ    350.0f    // ช่วงความถี่ปีกยุง
#define BAND_HI_HZ    800.0f
#define RATIO_MIN     0.4f
#define FRAMES_NEEDED 3

I2SClass i2s;
static int32_t raw[N];
static float vReal[N], vImag[N];
ArduinoFFT<float> fft(vReal, vImag, N, SAMPLE_RATE);

void setup() {
  Serial.begin(115200);
  delay(1500);
  i2s.setPins(I2S_SCK, I2S_WS, -1, I2S_SD);
  bool ok = i2s.begin(I2S_MODE_STD, SAMPLE_RATE, I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO, I2S_STD_SLOT_LEFT);
  Serial.printf("INMP441 I2S %s\n", ok ? "ok" : "FAILED");
}

void loop() {
  static int hits = 0;   // จำนวนเฟรมติดกันที่ผ่านกฎ

  size_t n = i2s.readBytes((char *)raw, sizeof(raw)) / 4;
  if (n < N) { Serial.println("no data"); delay(200); return; }

  // ตัวอย่างเสียง 24 บิตอยู่ในบิตบนของ 32 บิต -> เลื่อนลง 8 แล้วตัด DC ออก
  float mean = 0;
  for (int i = 0; i < N; i++) mean += raw[i] >> 8;
  mean /= N;
  float acc = 0;
  for (int i = 0; i < N; i++) {
    vReal[i] = (raw[i] >> 8) - mean;
    vImag[i] = 0;
    acc += vReal[i] * vReal[i];
  }
  float rms = sqrtf(acc / N);
  float dbfs = rms < 1 ? -120.0f : 20.0f * log10f(rms / 8388608.0f);

  uint32_t t0 = micros();
  fft.windowing(FFTWindow::Hann, FFTDirection::Forward);
  fft.compute(FFTDirection::Forward);
  fft.complexToMagnitude();          // ผลอยู่ใน vReal[0 .. N/2-1]
  float fftMs = (micros() - t0) / 1000.0f;

  // หาความถี่ที่ดังสุด และสัดส่วนพลังงานในช่วงยุง (ข้ามช่อง 0 = DC)
  const float binHz = (float)SAMPLE_RATE / N;
  float total = 0, band = 0, peakMag = 0;
  int peakBin = 1;
  for (int k = 1; k < N / 2; k++) {
    float e = vReal[k] * vReal[k];
    float hz = k * binHz;
    total += e;
    if (hz >= BAND_LO_HZ && hz <= BAND_HI_HZ) band += e;
    if (vReal[k] > peakMag) { peakMag = vReal[k]; peakBin = k; }
  }
  float peakHz = peakBin * binHz;
  float ratio = total > 0 ? band / total : 0;

  bool pass = ratio > RATIO_MIN && peakHz >= BAND_LO_HZ && peakHz <= BAND_HI_HZ;
  hits = pass ? hits + 1 : 0;
  bool detect = hits >= FRAMES_NEEDED;

  Serial.printf("peak_hz:%.0f\tratio:%.2f\tdbfs:%.1f\tfft_ms:%.1f%s\n",
                peakHz, ratio, dbfs, fftMs, detect ? "\tDETECT" : "");
}
