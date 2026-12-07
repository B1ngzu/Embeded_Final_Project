// ทดสอบเซอร์โว MG996R อย่างเดียว (ไม่มี AI / ESP-NOW) ใช้หาค่า SERVO_CLOSED_US / SERVO_OPEN_US ให้ node.ino
// สร้าง PWM 50 Hz แบบเดียวกับ servoSet() ใน node/node.ino
//
// สาย: ส้ม -> GPIO17 (J1 #10), น้ำตาล -> GND, แดง -> 5V จาก LM2596 (GND ของ LM2596 ต้องต่อกับ GND ของ ESP32)
//   ขา 5Vin ของบอร์ดรุ่นนี้เป็นไฟเข้าอย่างเดียว ไม่มีไฟจาก USB ออกมา ใช้เลี้ยงเซอร์โวไม่ได้
//   ถ้าบอร์ดรีเซ็ตเองตอนเซอร์โวขยับ บรรทัดแรกหลังบูตจะขึ้น BROWNOUT = ไฟไม่พอ
//
// มุมโดยประมาณของ MG996R รุ่น 180 องศา: 500 us = 0 องศา, 1500 us = 90 องศา, 2500 us = 180 องศา
// (แต่ละตัวคลาดได้หลายองศา ใช้หามุมของฝาจริงแล้วค่อยจดเป็นค่า us)
//
// Serial Monitor 115200 ตั้ง line ending เป็น "Newline":
//   บูตมาจะไปที่ค่าปิด (SERVO_CLOSED_US) แล้วรอคำสั่ง (ไม่สลับเอง)
//   พิมพ์ 0-180      -> ไปที่มุมนั้น (องศา) แล้วหยุดสลับ
//   พิมพ์ 500-2500   -> ไปที่ pulse นั้น (ไมโครวินาที) แล้วหยุดสลับ
//   c / o            -> ไปที่ค่าปิด / เปิดใน node.ino ตอนนี้ (500 / 2500 us)
//   s                -> สลับ 45 <-> 135 องศา (ห่างกัน 90 องศา) ทุก 2 วิ
#include <esp_system.h>

#define SERVO_PIN       17
#define SERVO_CLOSED_US 500    // ค่าเดียวกับ node.ino ตอนนี้ (0 องศา ฝาปิด)
#define SERVO_OPEN_US   2500   // 180 องศา ฝาเปิด
#define SWAP_A_DEG      45     // สลับไปมา 90 องศา โดยไม่ไปใกล้ปลายทาง 0 / 180 ที่อาจชนตัวหยุด
#define SWAP_B_DEG      135
#define SWAP_MS         2000

#define START_DEG       0      // มุมตอนบูต
static bool autoSwap = false;

long degToUs(long deg) { return 500 + deg * 2000 / 180; }

void servoSet(long us) {
  us = constrain(us, 500, 2500);              // นอกช่วงนี้เซอร์โวส่วนใหญ่จะดันชนตัวหยุดแล้วร้อน
  ledcWrite(SERVO_PIN, us * 16384 / 20000);   // 50 Hz = 20 ms ต่อรอบ, 14 บิต = 16384 ช่อง
  Serial.printf("servo %ld us (~%ld deg)\n", us, (us - 500) * 180 / 2000);
}

void setup() {
  Serial.begin(115200);
  delay(1500);
  if (esp_reset_reason() == ESP_RST_BROWNOUT)
    Serial.println("!! last reset = BROWNOUT: servo pulled the 5 V down, power it from the LM2596");
  ledcAttach(SERVO_PIN, 50, 14);
  servoSet(SERVO_CLOSED_US);                  // บูตไปตำแหน่งปิดเหมือน node.ino ฝาจะไม่สะบัด
  Serial.println("waiting · type 0-180 (deg), 500-2500 (us), c, o, or s (swap 45 <-> 135 deg)");
}

void loop() {
  static uint32_t last = millis();
  static bool atB = false;
  if (Serial.available()) {
    String s = Serial.readStringUntil('\n');
    s.trim();
    if (s == "c") { autoSwap = false; servoSet(SERVO_CLOSED_US); }
    else if (s == "o") { autoSwap = false; servoSet(SERVO_OPEN_US); }
    else if (s == "s") { autoSwap = true; Serial.println("auto swap on"); }
    else if (s.length() && isDigit(s[0])) {
      long v = s.toInt();
      autoSwap = false;
      if (v <= 180) servoSet(degToUs(v));      // 0-180 = องศา
      else servoSet(v);                         // มากกว่านั้น = ไมโครวินาที
    }
  }
  if (autoSwap && millis() - last >= SWAP_MS) {
    last = millis();
    atB = !atB;
    servoSet(degToUs(atB ? SWAP_B_DEG : SWAP_A_DEG));
  }
}
