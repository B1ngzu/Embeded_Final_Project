// ดูว่าแผ่นความร้อนร้อนได้สูงสุดเท่าไหร่ ไม่คุม 35-37 C และไม่มีตัดเมื่อเปิดนานแล้วร้อนไม่ขึ้น
// ใช้ขาเดียวกับ node/node.ino: GPIO18 -> Gate ของ IRLZ44N ตัวที่ 1, DS18B20 -> GPIO7
//
// Serial Monitor 115200 ตั้ง line ending เป็น "Newline"
//   h = เปิดค้าง · x = ปิด (บูตมาปิดเสมอ) · t70 = คุมให้คงที่ 70 C (ช่วง ±1 C) และบอกว่าใช้กี่วิถึง
// พิมพ์ทุก 1 วิ: อุณหภูมิ, ขึ้นกี่องศาใน 1 นาทีล่าสุด, สูงสุดที่เคยเห็น, เปิดมานานเท่าไหร่
//
// ยังตัดเองแค่ 2 กรณี (ไม่ได้คุม แค่กันไฟไหม้ตอนไม่มีคนดู):
//   - ถึง HARD_MAX_C: สายหัววัด DS18B20, เทป และฉนวน jumper ทนได้ราว 80 C
//   - อ่าน DS18B20 ไม่ได้: มองไม่เห็นว่าร้อนแค่ไหน
#include <OneWire.h>
#include <DallasTemperature.h>

#define HEATER_PIN  18
#define DS18B20_PIN 7
#define HARD_MAX_C  80.0f

OneWire oneWire(DS18B20_PIN);
DallasTemperature ds(&oneWire);
static bool heaterOn = false;
static uint32_t onSince = 0;
static float maxC = -100, hist[60];   // อุณหภูมิ 60 วิล่าสุด ใช้คิดอัตราขึ้นต่อนาที
static int histN = 0;
static float holdC = NAN;             // t70 = คุมให้อยู่ที่ 70 C (เปิดต่ำกว่า 69, ปิดเกิน 71) · NAN = ไม่คุม
static uint32_t reachedAt = 0;        // เวลาที่ถึงเป้าครั้งแรก (วัดว่าใช้เวลากี่วิ)

void heaterSet(bool on, const char *why) {
  heaterOn = on;
  digitalWrite(HEATER_PIN, on ? HIGH : LOW);
  if (on) onSince = millis();
  Serial.printf(">>> heater %s (%s)\n", on ? "ON" : "OFF", why);
}

float readTempC() {
  float t = ds.getTempCByIndex(0);
  ds.requestTemperatures();
  if (t == DEVICE_DISCONNECTED_C || t == 85.0f) return NAN;   // 85 = ค่าตอนเพิ่งเปิดไฟ
  return t;
}

void setup() {
  pinMode(HEATER_PIN, OUTPUT);
  digitalWrite(HEATER_PIN, LOW);
  Serial.begin(115200);
  delay(1500);
  ds.begin();
  ds.setWaitForConversion(false);
  ds.requestTemperatures();
  Serial.printf("heater free-run test · DS18B20 found: %d · hard cut at %.0f C\n", ds.getDeviceCount(), HARD_MAX_C);
  Serial.println("heater OFF · type h = on, x = off, t70 = hold at 70 C");
}

void loop() {
  if (Serial.available()) {
    String s = Serial.readStringUntil('\n');
    s.trim();
    if (s == "h") { holdC = NAN; heaterSet(true, "typed h"); }
    else if (s == "x") { holdC = NAN; heaterSet(false, "typed x"); }
    else if (s.startsWith("t") && s.length() > 1) {
      holdC = constrain(s.substring(1).toFloat(), 25.0f, HARD_MAX_C - 5);
      reachedAt = 0;
      Serial.printf(">>> hold at %.1f C (on below %.1f, off above %.1f)\n", holdC, holdC - 1, holdC + 1);
      heaterSet(true, "hold start");
    }
  }

  static uint32_t last = 0;
  if (millis() - last < 1000) return;
  last = millis();

  float t = readTempC();
  if (isnan(t)) {
    if (heaterOn) heaterSet(false, "DS18B20 not readable");
    Serial.println("temp  --.- C  (DS18B20 not readable: check GPIO7 wire)");
    return;
  }
  if (t > maxC) maxC = t;
  if (heaterOn && t >= HARD_MAX_C) { holdC = NAN; heaterSet(false, "hit hard max"); }
  if (!isnan(holdC)) {
    if (!reachedAt && t >= holdC) {
      reachedAt = millis();
      Serial.printf(">>> reached %.1f C after %lus\n", holdC, (unsigned long)((reachedAt - onSince) / 1000));
    }
    if (heaterOn && t > holdC + 1) heaterSet(false, "above hold band");
    else if (!heaterOn && t < holdC - 1) heaterSet(true, "below hold band");
  }

  float perMin = NAN;
  if (histN == 60) perMin = t - hist[0];
  if (histN < 60) hist[histN++] = t;
  else { memmove(hist, hist + 1, sizeof(float) * 59); hist[59] = t; }

  Serial.printf("[%5lus] temp %5.1f C  max %5.1f C  ", (unsigned long)(millis() / 1000), t, maxC);
  if (isnan(perMin)) Serial.print("rise  --.- C/min  ");
  else Serial.printf("rise %+5.1f C/min  ", perMin);
  if (heaterOn) Serial.printf("heater ON for %lus\n", (unsigned long)((millis() - onSince) / 1000));
  else Serial.println("heater OFF");
}
