// ทดสอบเซนเซอร์ I2C ของ gateway: BH1750 (แสง) + SCD40 (CO2 / อุณหภูมิ / ความชื้น) ไม่มี Wi-Fi / MQTT
// ขา I2C, address และไลบรารีเดียวกับ gateway/gateway.ino: SDA=15, SCL=16, BH1750 0x23, SCD40 0x62
//
// สาย: VCC ทั้งสองตัว -> 3V3, GND -> GND, SDA -> GPIO15, SCL -> GPIO16, BH1750 ADDR ปล่อยว่าง (= 0x23)
//
// พิมพ์ทุก 1 วิ: lux · SCD40 ออกค่าใหม่ทุก 5 วิ (ค่าแรกหลังเปิดราว 5 วิ)
//   ลองเอามือบัง BH1750 -> lux ลด · ส่องไฟฉายมือถือ -> lux พุ่ง
//   หายใจใส่ SCD40 ใกล้ ๆ -> CO2 ขึ้นหลักพัน แล้วค่อย ๆ ลง
#include <Wire.h>
#include <BH1750.h>
#include <SparkFun_SCD4x_Arduino_Library.h>

#define I2C_SDA 15
#define I2C_SCL 16

BH1750 lightMeter(0x23);
SCD4x scd40;
static bool bhOk = false, scdOk = false;
static uint16_t co2 = 0;
static float scdT = NAN, scdRh = NAN;

void scan() {
  Serial.print("I2C scan:");
  int n = 0;
  for (uint8_t a = 1; a < 127; a++) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) { Serial.printf(" 0x%02X", a); n++; }
  }
  Serial.println(n ? "   (want 0x23 = BH1750, 0x62 = SCD40)" : " nothing -> check VCC/GND and that SDA/SCL are not swapped");
}

void startSensors() {
  if (!bhOk) bhOk = lightMeter.begin(BH1750::CONTINUOUS_HIGH_RES_MODE, 0x23, &Wire);
  if (!scdOk) scdOk = scd40.begin(Wire);
  Serial.printf("BH1750 %s · SCD40 %s\n", bhOk ? "ok" : "NOT FOUND", scdOk ? "ok (first reading in ~5 s)" : "NOT FOUND");
}

void setup() {
  Serial.begin(115200);
  delay(1500);
  // เช็กสายก่อนเริ่ม I2C: โมดูล BH1750/SCD40 มี R pull-up ขึ้น VCC บนบอร์ดอยู่แล้ว
  //   ดึงลงภายใน (pull-down ~45k) แล้วยังอ่านได้ 1 = มี pull-up ภายนอก = โมดูลมีไฟและสายถึงขานี้
  //   ได้ 0 = ไม่มี pull-up: VCC ไม่ถึงโมดูล หรือสายไม่ได้อยู่ที่ขานี้
  //   ดึงขึ้นภายในแล้วอ่านได้ 0 = ขานี้ช็อตลง GND
  for (int pin : {I2C_SDA, I2C_SCL}) {
    pinMode(pin, INPUT_PULLDOWN); delay(5); int dn = digitalRead(pin);
    pinMode(pin, INPUT_PULLUP);   delay(5); int up = digitalRead(pin);
    Serial.printf("GPIO%d (%s): pull-down->%d pull-up->%d  => %s\n", pin, pin == I2C_SDA ? "SDA" : "SCL", dn, up,
                  dn ? "module pull-up seen (VCC + wire OK)" : up ? "NO pull-up: no VCC at module or wire not on this pin"
                                                                  : "stuck LOW: shorted to GND?");
  }
  // ลองสลับ SDA/SCL ก่อน: ถ้าสลับแล้วเจอ แปลว่าสาย SDA กับ SCL ต่อสลับกัน
  Wire.begin(I2C_SCL, I2C_SDA);
  Serial.print("[swapped: SDA=16 SCL=15] ");
  scan();
  Wire.end();
  Wire.begin(I2C_SDA, I2C_SCL);
  Serial.print("[correct: SDA=15 SCL=16] ");
  scan();
  startSensors();
}

void loop() {
  static uint32_t lastRetry = 0;
  if ((!bhOk || !scdOk) && millis() - lastRetry > 5000) {   // เผื่อเพิ่งเสียบสาย
    lastRetry = millis();
    scan();
    startSensors();
  }

  if (scdOk && scd40.readMeasurement()) {   // true เฉพาะตอนมีค่าใหม่
    co2 = scd40.getCO2();
    scdT = scd40.getTemperature();
    scdRh = scd40.getHumidity();
  }

  float lux = bhOk ? lightMeter.readLightLevel() : NAN;
  Serial.printf("lux %7.1f   co2 %4u ppm   temp %5.1f C   rh %3.0f %%\n", lux, co2, scdT, scdRh);
  delay(1000);
}
