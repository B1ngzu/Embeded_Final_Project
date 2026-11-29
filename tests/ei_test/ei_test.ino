// ทดสอบโมเดล Edge Impulse (MozTrap) บนบอร์ดจริงกับไมค์ INMP441
// อัดเสียง 1 วินาที -> run_classifier() -> พิมพ์คะแนน Mosquito/Noise และเวลาที่ใช้
//
// สายไมค์เหมือน tests/mic_test: VDD->3V3, GND->GND, L/R->GND, SCK->GPIO4, WS->GPIO5, SD->GPIO6
// ต้องมีไลบรารี MozTrap_inferencing (export จาก Edge Impulse เป็น Arduino library)
//
// เป็นแบบอัดแล้วค่อยคิดทีละรอบ เสียงช่วงที่บอร์ดกำลังคิดจะไม่ถูกฟัง
// ใช้ทดสอบว่าโมเดลทำงานได้และวัดเวลาเท่านั้น แบบฟังต่อเนื่องทำตอนรวมเข้า node.ino
#include <ESP_I2S.h>
#include <MozTrap_inferencing.h>

#define I2S_SCK 4
#define I2S_WS  5
#define I2S_SD  6

// ขยายเสียงก่อนส่งเข้าโมเดล ถ้าเปิดเสียงยุงแล้วคะแนน Mosquito ไม่ขึ้นเลย ลองเพิ่มเป็น 4 หรือ 8
// (ตัวอย่างของ Edge Impulse สำหรับ ESP32 ใช้ 8 แต่เป็นไมค์คนละรุ่นกับเรา)
#define GAIN 1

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

I2SClass i2s;
static int16_t audio[EI_CLASSIFIER_RAW_SAMPLE_COUNT];   // 16000 ค่า = 1 วินาที
static float   levelDbfs = NAN;   // ความดังของเสียง 1 วินาทีที่ส่งเข้าโมเดล (เงียบ ~ -60, ปรบมือ ~ -15)
static int32_t peakAbs = 0;       // ค่าที่ห่างจากศูนย์มากสุด (32767 = เต็มสเกล / เสียงแตก)

// ไลบรารีขอข้อมูลเป็นช่วง ๆ ผ่านฟังก์ชันนี้ แปลง int16 -> float ให้
static int getAudio(size_t offset, size_t length, float *out) {
  numpy::int16_to_float(&audio[offset], out, length);
  return 0;
}

// อ่านไมค์ให้ครบ 1 วินาที แล้วแปลง 24 บิตเป็น 16 บิตแบบเดียวกับไฟล์ WAV ที่ใช้เทรน
static bool record() {
  static int32_t chunk[512];
  size_t filled = 0;
  while (filled < EI_CLASSIFIER_RAW_SAMPLE_COUNT) {
    size_t n = i2s.readBytes((char *)chunk, sizeof(chunk)) / 4;
    if (n == 0) return false;
    for (size_t i = 0; i < n && filled < EI_CLASSIFIER_RAW_SAMPLE_COUNT; i++) {
      float y = hp2.run(hp1.run((float)(chunk[i] >> 8)));   // ค่า 24 บิต ตัดเสียงหึ่งแอร์ออก
      int32_t s = (int32_t)(y / 256.0f) * GAIN;             // เหลือ 16 บิตบน
      audio[filled++] = (int16_t)constrain(s, -32768, 32767);
    }
  }
  // ตัด DC ออก (ไมค์มีค่าเฉลี่ยไม่เป็นศูนย์)
  int32_t sum = 0;
  for (int i = 0; i < EI_CLASSIFIER_RAW_SAMPLE_COUNT; i++) sum += audio[i];
  int16_t mean = sum / EI_CLASSIFIER_RAW_SAMPLE_COUNT;
  double acc = 0;
  peakAbs = 0;
  for (int i = 0; i < EI_CLASSIFIER_RAW_SAMPLE_COUNT; i++) {
    audio[i] -= mean;
    acc += (double)audio[i] * audio[i];
    if (abs(audio[i]) > peakAbs) peakAbs = abs(audio[i]);
  }
  double rms = sqrt(acc / EI_CLASSIFIER_RAW_SAMPLE_COUNT);
  levelDbfs = rms < 1 ? -96.0f : 20.0f * log10(rms / 32768.0);
  return true;
}

void setup() {
  Serial.begin(115200);
  delay(1500);
  hpfInit();
  i2s.setPins(I2S_SCK, I2S_WS, -1, I2S_SD);
  bool ok = i2s.begin(I2S_MODE_STD, EI_CLASSIFIER_FREQUENCY, I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO, I2S_STD_SLOT_LEFT);
  Serial.printf("INMP441 I2S %s  model %d Hz, %d samples, labels: %s / %s\n",
                ok ? "ok" : "FAILED", EI_CLASSIFIER_FREQUENCY, EI_CLASSIFIER_RAW_SAMPLE_COUNT,
                ei_classifier_inferencing_categories[0], ei_classifier_inferencing_categories[1]);
}

void loop() {
  if (!record()) { Serial.println("no data from mic"); delay(500); return; }

  signal_t signal;
  signal.total_length = EI_CLASSIFIER_RAW_SAMPLE_COUNT;
  signal.get_data = &getAudio;

  ei_impulse_result_t result = {0};
  EI_IMPULSE_ERROR err = run_classifier(&signal, &result, false);
  if (err != EI_IMPULSE_OK) { Serial.printf("run_classifier error %d\n", err); return; }

  // ป้ายเรียงตามที่เทรน: [0] = Mosquito, [1] = Noise
  float mosq = result.classification[0].value;
  Serial.printf("mosquito:%.2f\tnoise:%.2f\tdbfs:%.1f\tpeak:%ld\tdsp_ms:%d\tnn_ms:%d%s\n",
                mosq, result.classification[1].value, levelDbfs, (long)peakAbs,
                result.timing.dsp, result.timing.classification,
                mosq > 0.8f ? "\tMOSQUITO" : "");
}
