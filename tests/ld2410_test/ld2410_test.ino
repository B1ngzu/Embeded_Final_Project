// ทดสอบ LD2410C (เรดาร์ 24 GHz ตรวจว่ามีคนอยู่) อย่างเดียว ไม่มี Wi-Fi / MQTT
// ขาเดียวกับ gateway/gateway.ino: UART1 TX=GPIO17 -> RX ของ LD2410C, RX=GPIO18 <- TX ของ LD2410C, OUT -> GPIO8, 256000 baud
// gateway.ino ตอนนี้ใช้แค่ขา OUT (HIGH = มีคน) ส่วน UART ในไฟล์นี้ใช้ดูระยะและพลังงานของเป้า ช่วยเลือกตำแหน่งติดตั้ง
//
// ไฟ: VCC ต้อง 5V -> ใช้ OUT+ ของ LM2596 (ตั้ง 5.0V แล้ว) เพราะขา 5Vin ของบอร์ดรุ่นนี้ไม่มีไฟออก
//     GND ของ LD2410C, LM2596 และ ESP32 ต้องต่อรวมกัน · ขาสัญญาณของ LD2410C เป็น 3.3V ต่อ ESP32 ตรงได้
// ถ้ารันบนบอร์ด node: ถอดเซอร์โว (GPIO17) และฮีตเตอร์ (GPIO18) ออกก่อน เพราะใช้ขาเดียวกัน
//
// Serial Monitor 115200 · พิมพ์ทุก 0.5 วิ เช่น
//   out:1  moving+still  moving 120 cm (e 45)  still 85 cm (e 30)
#define LD_TX  17   // ESP32 ส่ง  -> RX ของ LD2410C
#define LD_RX  18   // ESP32 รับ <- TX ของ LD2410C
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

void setup() {
  Serial.begin(115200);
  delay(1500);
  pinMode(LD_OUT, INPUT);
  Serial1.begin(256000, SERIAL_8N1, LD_RX, LD_TX);
  Serial.println("LD2410C test · OUT on GPIO8, UART RX=18 TX=17 @256000");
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
    Serial.println("no UART data -> check 5V power, GND, and that TX/RX are crossed (LD TX -> GPIO18)");
  } else {
    Serial.println("UART data but no valid frame -> TX/RX swapped or wrong baud");
  }
}
