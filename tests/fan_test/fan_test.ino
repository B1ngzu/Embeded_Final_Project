// ทดสอบพัดลม 4 ขา (Arctic P12 Pro PST) อย่างเดียว ไม่มี Wi-Fi / MQTT / AI
// ขาเดียวกับ node/node.ino และ docs/fan-wiring-3d.html (ทาง A):
//   GPIO15 -> Gate ของ IRLZ44N ตัวที่ 2 (R 4.7k Gate->GND) · Drain -> พัดลม ขา 4 (PWM) · Source -> GND
//   GPIO16 <- พัดลม ขา 3 (TACH) + R 4.7k ขึ้น 3V3 · พัดลม ขา 2 <- แจ็ค +12V ตรง · ขา 1 -> GND ร่วม
//
// Serial Monitor 115200 (Both NL & CR หรือ Newline ก็ได้):
//   o / c         = เปิด 100% / ปิด 0%
//   พิมพ์ 0-100   = ตั้งความเร็วเป็น %
//   i             = สลับ FAN_PWM_INVERTED (ถ้าสั่ง 0 แล้วหมุนแรงสุด แปลว่าต้องสลับ)
//   s             = ไล่ 0 -> 25 -> 50 -> 75 -> 100 ทีละ 5 วิ แล้วกลับ 0
// พิมพ์ทุก 1 วิ เช่น  fan  50%  (gpio15 duty 128/256, inverted 1)  1210 rpm  (40 pulses)
#define FAN_PWM_PIN  15
#define FAN_TACH_PIN 16
#define FAN_PWM_HZ   25000   // มาตรฐานพัดลม PC 4 ขา

static bool inverted = true;   // 1 = ขับผ่าน MOSFET (open-drain) เหมือน node.ino
static int pct = 0;
static volatile uint32_t pulses = 0;
static volatile uint32_t lastPulseUs = 0;
// พัดลมหมุนเร็วสุดราว 3000 rpm = 100 พัลส์/วิ (ห่างกัน 10 ms) · พัลส์ที่ห่างกันไม่ถึง 2 ms คือสัญญาณรบกวน ไม่นับ
void IRAM_ATTR onTach() { uint32_t t = micros(); if (t - lastPulseUs > 2000) { pulses++; lastPulseUs = t; } }

static int sweepStep = -1;      // -1 = ไม่ได้ไล่อยู่
static uint32_t sweepAt = 0;

static void fanSet(int p) {
  pct = constrain(p, 0, 100);
  int d = pct * 256 / 100;                 // 0..256 · 256 = HIGH ค้าง ไม่มีขอบ PWM รบกวนสาย TACH
  int duty = inverted ? 256 - d : d;
  ledcWrite(FAN_PWM_PIN, duty);
  Serial.printf(">>> fan %d%% (gpio15 duty %d/256, inverted %d)\n", pct, duty, inverted);
}

void setup() {
  Serial.begin(115200);
  delay(1500);
  ledcAttach(FAN_PWM_PIN, FAN_PWM_HZ, 8);
  fanSet(0);
  // ดูขา TACH ก่อนเริ่ม: ต้องเป็น 1 (R pull-up ทำงาน) ถ้าเป็น 0 ทั้งที่พัดลมหยุด = สายผิดหรือช็อต GND
  pinMode(FAN_TACH_PIN, INPUT_PULLUP);
  delay(5);
  Serial.printf("fan test · PWM GPIO%d @%d Hz · TACH GPIO%d idle level %d (should be 1)\n",
                FAN_PWM_PIN, FAN_PWM_HZ, FAN_TACH_PIN, digitalRead(FAN_TACH_PIN));
  attachInterrupt(digitalPinToInterrupt(FAN_TACH_PIN), onTach, FALLING);
  Serial.println("type o = on (100%), c = off (0%), 0-100 = speed %, i = flip inverted, s = sweep");
}

void loop() {
  if (Serial.available()) {
    String s = Serial.readStringUntil('\n');
    s.trim();
    if (s == "o") { sweepStep = -1; fanSet(100); }
    else if (s == "c") { sweepStep = -1; fanSet(0); }
    else if (s == "i") { inverted = !inverted; fanSet(pct); }
    else if (s == "s") { sweepStep = 0; sweepAt = millis(); fanSet(0); }
    else if (s.length() && isDigit(s[0])) { sweepStep = -1; fanSet(s.toInt()); }
  }

  if (sweepStep >= 0 && millis() - sweepAt >= 5000) {
    sweepAt = millis();
    sweepStep++;
    if (sweepStep <= 4) fanSet(sweepStep * 25);
    else { sweepStep = -1; fanSet(0); Serial.println("sweep done"); }
  }

  static uint32_t last = 0, lastPulses = 0;
  if (millis() - last < 1000) return;
  uint32_t now = millis(), p = pulses;
  uint32_t n = p - lastPulses;
  float rpm = n * 60000.0f / 2.0f / (now - last);   // 2 pulses per turn
  last = now; lastPulses = p;
  Serial.printf("fan %3d%%  %5.0f rpm  (%lu pulses)%s\n", pct, rpm, (unsigned long)n,
                pct >= 25 && n == 0 ? "  <- no TACH pulses: fan not spinning, or pin 3 / pull-up not wired" : "");
}
