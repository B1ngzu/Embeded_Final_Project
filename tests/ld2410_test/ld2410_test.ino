// ทดสอบ LD2410C (เรดาร์ 24 GHz ตรวจว่ามีคนอยู่) อย่างเดียว ไม่มี Wi-Fi / MQTT
// LD2410C ย้ายมาอยู่บอร์ด node (6 ธ.ค.) เพราะต้องใช้ 5V จาก LM2596 ที่อยู่ฝั่ง node
// ใช้ขาว่างที่ไม่ชนกับไมค์ (4/5/6), DS18B20 (7), พัดลม (15/16), เซอร์โว (17), ฮีตเตอร์ (18) ต่อแล้วใช้ต่อได้เลย:
//   OUT -> GPIO8 · TX ของ LD2410C -> GPIO9 (ESP32 รับ) · RX ของ LD2410C <- GPIO10 (ESP32 ส่ง) · UART1 256000 baud
// node ใช้แค่ขา OUT (HIGH = มีคน) ก็พอ ส่วน UART ในไฟล์นี้ใช้ดูระยะและพลังงานของเป้า ช่วยเลือกตำแหน่งติดตั้ง
//
// ไฟ: VCC ต้อง 5V -> ราง 5V จาก OUT+ ของ LM2596 (ตั้ง 5.0V แล้ว) เพราะขา 5Vin ของบอร์ดรุ่นนี้ไม่มีไฟออก
//     GND ของ LD2410C, LM2596 และ ESP32 ต้องต่อรวมกัน · ขาสัญญาณของ LD2410C เป็น 3.3V ต่อ ESP32 ตรงได้
//
// Serial Monitor 115200 · พิมพ์ทุก 0.5 วิ เช่น
//   out:1  moving+still  moving 120 cm (e 45)  still 85 cm (e 30)
#define LD_TX  10   // ESP32 ส่ง  -> RX ของ LD2410C
#define LD_RX  9    // ESP32 รับ <- TX ของ LD2410C
#define LD_OUT 8    // HIGH = มีคน

// เฟรมรายงานของ LD2410: F4 F3 F2 F1 | ความยาว 2 ไบต์ | ข้อมูล | F8 F7 F6 F5
// ข้อมูลแบบพื้นฐาน: 02 AA | สถานะ | ระยะเป้าเคลื่อนที่ (2) | พลังงาน | ระยะเป้านิ่ง (2) | พลังงาน | ระยะตรวจจับ (2) | 55 00
static uint8_t buf[64];
static int len = 0;
static int state = 0, movCm = 0, movE = 0, stillCm = 0, stillE = 0;
static uint32_t lastFrame = 0, bytesIn = 0;

void feed(uint8_t b) {
  static const uint8_t HEAD[4] = {0xF4, 0xF3, 0xF2, 0xF1};
  if (len < 4) {                                  // หาหัวเฟรม
    if (b == HEAD[len]) buf[len++] = b;
    else if (b == HEAD[0]) { buf[0] = b; len = 1; }
    else len = 0;
    return;
  }
  buf[len++] = b;
  if (len < 6) return;
  int dataLen = buf[4] | (buf[5] << 8);
  if (dataLen < 9 || 6 + dataLen + 4 > (int)sizeof(buf)) { len = 0; return; }   // ไม่ใช่เฟรมรายงาน
  if (len < 6 + dataLen + 4) return;              // ยังไม่ครบ
  const uint8_t *d = buf + 6;
  if ((d[0] == 0x02 || d[0] == 0x01) && d[1] == 0xAA) {   // 02 = โหมดปกติ, 01 = engineering mode (ส่วนแรกเหมือนกัน)
    state = d[2];
    movCm = d[3] | (d[4] << 8);  movE = d[5];
    stillCm = d[6] | (d[7] << 8); stillE = d[8];
    lastFrame = millis();
  }
  len = 0;
}

// ฟัง UART 1.5 วิแล้วนับไบต์ที่เข้ามา
static uint32_t listen(int rx, int tx) {
  Serial1.end();
  Serial1.begin(256000, SERIAL_8N1, rx, tx);
  uint32_t n = 0, t0 = millis();
  while (millis() - t0 < 1500) while (Serial1.available()) { Serial1.read(); n++; }
  return n;
}

// ดูสายโดยไม่ใช้ UART: อ่านระดับขาแบบ pull-down แล้ว pull-up และนับการสลับ 0/1 ใน 0.5 วิ
//   มีการสลับ = มีข้อมูลวิ่ง · pull-down=1 ไม่สลับ = มีอะไรขับเป็น HIGH (TX ว่างอยู่) · pull-down=0 แต่ pull-up=1 = ขาลอย (ไม่ได้ต่อ)
static void probe(int pin) {
  pinMode(pin, INPUT_PULLDOWN); delay(5);
  int lvlDown = digitalRead(pin), last = lvlDown;
  uint32_t edges = 0, t0 = millis();
  while (millis() - t0 < 500) { int v = digitalRead(pin); if (v != last) { edges++; last = v; } }
  pinMode(pin, INPUT_PULLUP); delay(5);
  int lvlUp = digitalRead(pin);
  pinMode(pin, INPUT);
  const char *what = edges > 10 ? "DATA (signal toggling)" : lvlDown ? "driven HIGH, silent" : lvlUp ? "FLOATING (nothing connected)" : "driven LOW";
  Serial.printf("GPIO%d: pull-down=%d pull-up=%d edges=%lu -> %s\n", pin, lvlDown, lvlUp, (unsigned long)edges, what);
}

void setup() {
  Serial.begin(115200);
  delay(1500);
  probe(LD_RX);
  probe(LD_TX);
  probe(LD_OUT);
  // pull-down: ถ้าโมดูลไม่มีไฟ ขา OUT ลอยแล้วจะอ่านเป็น 0 แทนที่จะสุ่ม (โมดูลขับขา OUT เองได้ จึงไม่กระทบตอนมีไฟ)
  pinMode(LD_OUT, INPUT_PULLDOWN);
  Serial.println("LD2410C test · OUT on GPIO8, UART @256000");
  // เช็กสาย UART เอง: ลองตามผัง (RX=9) ก่อน ถ้าไม่มีข้อมูลลองสลับ (RX=10) ไม่ต้องย้ายสาย
  uint32_t a = listen(LD_RX, LD_TX);
  if (a < 20) a = 0;                     // 1-2 bytes = glitch when the port opens; the radar sends hundreds per second
  uint32_t b = a ? 0 : listen(LD_TX, LD_RX);
  if (b < 20) b = 0;
  if (a) Serial.printf("UART ok: %lu bytes on GPIO9 (wiring as planned)\n", (unsigned long)a);
  else if (b) Serial.printf("UART works only SWAPPED: %lu bytes on GPIO10 -> LD TX is on GPIO10, swap the TX/RX wires\n", (unsigned long)b);
  else Serial.println("no bytes on GPIO9 or GPIO10 -> LD2410C has no power or no common GND (check 5V rail, adapter, LM2596)");
  Serial1.end();
  if (!a && b) Serial1.begin(256000, SERIAL_8N1, LD_TX, LD_RX);   // ใช้แบบที่มีข้อมูลไปก่อน
  else Serial1.begin(256000, SERIAL_8N1, LD_RX, LD_TX);
}

void loop() {
  while (Serial1.available()) { feed(Serial1.read()); bytesIn++; }
  static uint32_t last = 0;
  if (millis() - last < 500) return;
  last = millis();
  static const char *NAME[] = {"none", "moving", "still", "moving+still"};
  Serial.printf("out:%d  ", digitalRead(LD_OUT));
  if (lastFrame && millis() - lastFrame < 1000) {
    Serial.printf("%-12s  moving %3d cm (e %3d)  still %3d cm (e %3d)\n", NAME[state & 3], movCm, movE, stillCm, stillE);
  } else if (bytesIn == 0) {
    Serial.println("no UART data -> LD2410C power/GND, or TX/RX wires (see the boot lines)");
  } else {
    Serial.println("UART data but no valid frame -> wrong baud or noisy wire");
  }
}
