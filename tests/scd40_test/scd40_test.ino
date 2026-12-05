// ทดสอบ SCD40 (CO2 / อุณหภูมิ / ความชื้น) อย่างเดียว ไม่มี Wi-Fi / MQTT
// ใช้ขา I2C และไลบรารีเดียวกับ gateway/gateway.ino (SDA=15, SCL=16, SparkFun SCD4x) ผ่านที่นี่แล้วย้ายไปบอร์ด gateway ได้เลย
//
// สาย: VCC -> 3V3, GND -> GND, SDA -> GPIO15, SCL -> GPIO16 (โมดูลมี pull-up บน I2C อยู่แล้ว)
//   ถ้ารันบนบอร์ด node: ถอดสายพัดลม (GPIO15 PWM / GPIO16 TACH) ออกก่อน เพราะใช้ขาเดียวกัน
//
// SCD40 วัดค่าใหม่ทุก 5 วิ ค่าแรกออกหลังเปิดประมาณ 5 วิ
//   ห้องปกติ ~400-1500 ppm · เป่าลมหายใจใส่ใกล้ ๆ -> CO2 พุ่งขึ้นหลักพัน แล้วค่อย ๆ ลง
// Serial Monitor 115200 (รูปแบบ key:value เปิดดูใน Serial Plotter ได้)
#include <Wire.h>
#include <SparkFun_SCD4x_Arduino_Library.h>

#define I2C_SDA 15
#define I2C_SCL 16

SCD4x scd40;
static bool scdOk = false;

// หาอุปกรณ์บนสาย I2C: SCD40 ต้องเจอที่ 0x62 (ถ้าต่อ BH1750 ไว้ด้วยจะเจอ 0x23)
void scan() {
  Serial.print("I2C scan:");
  int n = 0;
  for (uint8_t a = 1; a < 127; a++) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) { Serial.printf(" 0x%02X", a); n++; }
  }
  Serial.println(n ? "" : " nothing -> check VCC/GND and that SDA/SCL are not swapped");
}

void setup() {
  Serial.begin(115200);
  delay(1500);
  Wire.begin(I2C_SDA, I2C_SCL);
  scan();
  scdOk = scd40.begin(Wire);   // เริ่มวัดแบบต่อเนื่อง ทุก 5 วิ
  Serial.println(scdOk ? "SCD40 ok, first reading in ~5 s" : "SCD40 NOT FOUND (no 0x62 in the scan?)");
}

void loop() {
  if (!scdOk) {                // ลองใหม่ทุก 5 วิ เผื่อเพิ่งเสียบสาย
    delay(5000);
    scan();
    scdOk = scd40.begin(Wire);
    if (scdOk) Serial.println("SCD40 ok, first reading in ~5 s");
    return;
  }
  if (scd40.readMeasurement()) {   // true เฉพาะตอนมีค่าใหม่
    Serial.printf("co2_ppm:%u\ttemp_c:%.1f\trh:%.0f\n", scd40.getCO2(), scd40.getTemperature(), scd40.getHumidity());
  }
  delay(500);
}
