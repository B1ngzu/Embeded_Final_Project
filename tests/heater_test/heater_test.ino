// ทดสอบแผ่นความร้อน (ตัวล่อ ~37 C) + DS18B20 อย่างเดียว ใช้ขาและตัวเลขเดียวกับ node/node.ino
//
// สาย:
//   GPIO18 -> Gate ของ IRLZ44N  + R 4.7k จาก Gate ลง GND (กันเปิดเองตอนบูต)
//   Source ของ IRLZ44N -> GND
//   Drain ของ IRLZ44N  -> สายแผ่นความร้อนเส้นที่ 1
//   สายแผ่นความร้อนเส้นที่ 2 -> +12V (สายแดงของแจ็ค DC)
//   DS18B20 DAT -> GPIO7 (โมดูลมี pull-up แล้ว) · หัววัดแปะติดแผ่นความร้อนด้วยเทปฟอยล์
//   GND ของอะแดปเตอร์ 12V ต้องต่อรวมกับ GND ของ ESP32
//
// ความปลอดภัย:
//   - บูตมาฮีตเตอร์ปิด ต้องพิมพ์ h ก่อนถึงเริ่มคุมอุณหภูมิ · พิมพ์ x = ปิดทันที
//   - เปิดเมื่อต่ำกว่า 35 C ปิดเมื่อเกิน 37 C (เหมือน node.ino)
//   - ตัดทันทีถ้าถึง 40 C หรืออ่าน DS18B20 ไม่ได้ (เหมือน node.ino)
//   - เพิ่มในไฟล์นี้: เปิดค้าง 90 วิแล้วอุณหภูมิขึ้นไม่ถึง 1 C -> ตัดและล็อกไว้
//     (หัววัดอาจไม่ได้แปะกับแผ่น ถ้าปล่อยไว้แผ่นจะร้อนไปเรื่อย ๆ) พิมพ์ r เพื่อปลดล็อก
//
// Serial Monitor 115200 ตั้ง line ending เป็น "Newline"
#include <OneWire.h>
#include <DallasTemperature.h>

#define HEATER_PIN    18
#define DS18B20_PIN   7
#define ON_BELOW_C    35.0f
#define OFF_ABOVE_C   37.0f
#define MAX_C         40.0f
#define RISE_CHECK_MS 90000
#define RISE_MIN_C    1.0f

OneWire oneWire(DS18B20_PIN);
DallasTemperature ds(&oneWire);
static bool enabled = false, heaterOn = false, tripped = false;
static float onStartC = NAN;
static uint32_t onSince = 0;

void heaterSet(bool on) {
  if (on == heaterOn) return;
  heaterOn = on;
  digitalWrite(HEATER_PIN, on ? HIGH : LOW);
  if (on) { onSince = millis(); onStartC = NAN; }
  Serial.printf("heater %s\n", on ? "ON" : "OFF");
}

// คืนค่ารอบก่อนแล้วสั่งวัดรอบใหม่ (12 บิตใช้ ~750 ms, เรียกทุก 1 วิ)
float readTempC() {
  float t = ds.getTempCByIndex(0);
  ds.requestTemperatures();
  if (t == DEVICE_DISCONNECTED_C || t == 85.0f) return NAN;   // 85 = ค่าตอนเพิ่งเปิดไฟ ไม่ใช่ค่าจริง
  return t;
}

void setup() {
  pinMode(HEATER_PIN, OUTPUT);
  digitalWrite(HEATER_PIN, LOW);   // ปิดก่อนทำอย่างอื่น
  Serial.begin(115200);
  delay(1500);
  ds.begin();
  ds.setWaitForConversion(false);
  Serial.printf("DS18B20 found: %d\n", ds.getDeviceCount());
  ds.requestTemperatures();
  Serial.println("heater OFF · type h = start (35-37 C), x = stop, r = clear a trip");
}

void loop() {
  if (Serial.available()) {
    String s = Serial.readStringUntil('\n');
    s.trim();
    if (s == "h") { enabled = true; Serial.println(tripped ? "tripped: type r first" : "control ON"); }
    else if (s == "x") { enabled = false; heaterSet(false); Serial.println("control OFF"); }
    else if (s == "r") { tripped = false; Serial.println("trip cleared"); }
  }

  static uint32_t last = 0;
  if (millis() - last < 1000) return;
  last = millis();

  float t = readTempC();
  bool want = heaterOn ? t < OFF_ABOVE_C : t < ON_BELOW_C;
  const char *why = "";
  if (!enabled) { want = false; why = "(waiting: type h)"; }
  if (tripped) { want = false; why = "(TRIPPED: type r)"; }
  if (isnan(t)) { want = false; why = "(no DS18B20 reading -> OFF)"; }
  else if (t >= MAX_C) { want = false; why = "(>= 40 C -> OFF)"; }

  if (heaterOn && !isnan(t)) {
    if (isnan(onStartC)) onStartC = t;
    if (millis() - onSince >= RISE_CHECK_MS && t - onStartC < RISE_MIN_C) {
      tripped = true; want = false; why = "(TRIPPED)";
      Serial.printf("!! ON for 90 s but only +%.1f C -> is the DS18B20 taped to the film? heater locked off\n", t - onStartC);
    }
  }
  heaterSet(want);
  Serial.printf("[%5lus] temp %5.1f C  heater %-3s %s\n", (unsigned long)(millis() / 1000), t, heaterOn ? "ON" : "OFF", why);
}
