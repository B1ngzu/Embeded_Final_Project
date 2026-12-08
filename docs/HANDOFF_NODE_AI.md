# MozTrap: Handoff งาน Node + AI (สถานะ ณ 8 ธ.ค. 2026 วันพรีเซนต์ final)

> สำหรับเพื่อนในทีมหรือ Claude Code ที่จะเขียน docs / รายงานต่อ อ่านไฟล์นี้ก่อน แล้วอ่าน `docs/HANDOFF.md` (ของ Chawanwat), `docs/AI_TESTING.md`, `docs/HEATER_WIRING.md` และ `ai/audio/README.md` ประกอบ

## ผู้ใช้และกฎการทำงาน

- ผู้ใช้คือ **Ken (นภา, GitHub `B1ngzu`)** — Embedded Developer ฝั่ง **Sensor Node + AI**: ต่อวงจร node, เขียน test sketch, โค้ด node และเทรนโมเดล · รับผิดชอบ E1 (RTOS), E2 (ISR), E7 (on-device AI) และ AI ปิด loop (M4)
- ตอบ**ภาษาไทย สั้น ตรงประเด็น** ศัพท์เทคนิคใช้อังกฤษ · เรียกบอร์ดว่า **บอร์ด node / บอร์ด gateway**
- **ห้ามอ่าน ส่ง หรือ commit** `.env` และ `*/secrets.h` — ใช้ `secrets.example.h` แทน
- **commit / push เฉพาะเมื่อผู้ใช้สั่ง** ก่อน commit ทำ `docs/CHECKSHEET.md` ข้อ 8 ทุกครั้ง · **ห้ามใส่ `Co-Authored-By: Claude`** ใน commit

---

## สรุปสถานะ

- โค้ดทั้งหมดอยู่ใน **`main`** แล้ว (PR #4 node-control, PR #5 LINE command) · `node-control` ไม่มีอะไรค้าง
- **closed loop ทำงานบนบอร์ดจริงครบ:** ได้ยินยุง → เปิดฝา → พัดลมดูด → ปิดฝา → กลับไปฟัง และส่ง event ขึ้น dashboard
- ยังไม่ได้ทดสอบกับยุงจริง (ใช้เสียงยุงจากมือถือ) · field test 24 ชม. และ failure test F1–F5 ยังไม่มีผลบันทึก

---

## ฮาร์ดแวร์ node (ล่าสุด)

| ชิ้น | ขา ESP32-S3 | ไฟ / หมายเหตุ |
|---|---|---|
| INMP441 (ไมค์) | SCK 4 · WS 5 · SD 6 | 3V3 |
| DS18B20 (อุณหภูมิแผ่นความร้อน) | 7 | 3V3 + pull-up |
| LD2410C (radar คน) | OUT 8 · TX 9 · RX 10 | **5V จาก LM2596** (บอร์ดเลียนแบบไม่มี 5V ออก) · แสดงบน dashboard อย่างเดียว ไม่ได้คุมกับดัก |
| พัดลม 4 ขา | PWM 15 (ผ่าน IRLZ44N ตัวที่ 2, open-drain, `FAN_PWM_INVERTED 1`) · TACH 16 (+4.7k ไป 3V3) | ขา 2 รับ **12V ตรงจากแจ็ค** · ขา 1 → GND |
| เซอร์โว MG996R | 17 (50 Hz, 500–2500 µs) | 5V จาก LM2596 |
| แผ่นความร้อน | 18 → Gate IRLZ44N ตัวที่ 1 (+4.7k Gate→GND) | **5V จาก LM2596** (low-side switch) |

- **ไฟ:** อะแดปเตอร์ 12V 2A → แจ็ค → 12V ไปพัดลมขา 2 + ขา IN ของ LM2596 → 5V ไปเซอร์โว แผ่นความร้อน และ LD2410C · **GND ทุกตัวต่อร่วมกัน** · ESP32 ใช้ไฟจาก USB
- **MOSFET ทำอะไร:** ตัวที่ 1 เปิด/ปิด GND ของแผ่นความร้อน (ESP32 จ่ายกระแสให้แผ่นเองไม่ไหว) · ตัวที่ 2 ดึงขา PWM ของพัดลมลง GND ตามจังหวะ PWM (สัญญาณจึงกลับด้าน)
- บอร์ดทดลองมี 2 แผ่น ใช้บอร์ดละ 1 แผ่น · ผังสาย 3D ล่าสุด: `hardware/circuit-3d.html` (วงจร), `hardware/trap-3d.html` (ตัวกับดัก)
- **gateway:** BH1750 (0x23) + SCD40 (0x62) บน I2C SDA 15 / SCL 16

---

## `node/node.ino`

### FreeRTOS: 4 task + 2 ISR

| Task | Core | Prio | หน้าที่ |
|---|---|---|---|
| `audio` | 1 | 4 | อ่าน I2S ไม่หยุด → high-pass 200 Hz → stream buffer · คำนวณ dBFS ทุก 0.5 วิ |
| `control` | 0 | 3 | state machine ฝา/พัดลม + ฮีตเตอร์ + DS18B20 ทุก 1 วิ + rpm จาก TACH |
| `inference` | 1 | 2 | ทุก 0.5 วิ `run_classifier_continuous()` → ถ้ายุง → event group + queue |
| `comms` | 0 | 1 | ESP-NOW ไป gateway: detect ส่งทันที, telemetry ทุก 2 วิ, ACK + retry 3 ครั้ง |

- **เหตุผลเรื่อง priority:** เทียบกันเฉพาะใน core เดียวกัน · core 1: `audio` สูงกว่า `inference` เพื่อให้อัดเสียงไม่หลุดระหว่างที่ AI คิด · core 0: `control` สูงกว่า `comms` เพื่อให้ตัดฮีตเตอร์ได้ทันทีแม้ Wi-Fi ยุ่ง
- **IPC:** stream buffer (เสียง), queue `detections`, event group `trapEvents` (`BIT_MOSQUITO`, `BIT_LISTEN`), mutex `logLock` (Serial)
- **ISR:** `onTach()` นับขาลงของ TACH (2 พัลส์/รอบ, กันสัญญาณรบกวน 2 ms) → rpm = พัลส์ต่อวินาที × 30 · `onPresence()` อ่าน OUT ของ LD2410C

### Timeline 1 รอบดัก (~18 วิ)

| ขั้น | เวลา | ค่าในโค้ด |
|---|---|---|
| ฟัง + ยืนยัน | ~2.5 วิ | หน้าต่าง 1 วิ เลื่อนทุก 0.5 วิ · Mosquito > 0.8 ติดกัน **4** รอบ (`DETECT_THRESHOLD`, `DETECT_IN_A_ROW`) · AI 94 ms/รอบ |
| OPENING | 0.8 วิ | เซอร์โวไป 180° (`SERVO_OPEN_US 2500`, `SERVO_MOVE_MS 800`) |
| SUCKING | 10 วิ | พัดลม 100% (`SUCK_MS`) · ถ้าผ่าน 6 วิแล้ว < 300 rpm → log `fan stall?` |
| CLOSING | 0.8 วิ | เซอร์โวกลับ 0° (`SERVO_CLOSED_US 500`) ขณะพัดลมยังหมุน |
| SETTLING | 4 วิ | ปิดพัดลมรอหยุดสนิท (`QUIET_MS`) แล้วค่อย set `BIT_LISTEN` |

ระหว่าง OPENING–SETTLING ไม่นับผล AI เพราะเสียงพัดลมเคยได้คะแนนยุง 0.70

### ความปลอดภัย

- บูตมา: ฮีตเตอร์ปิด พัดลมปิด ฝาปิด ก่อนสร้าง task
- **ฮีตเตอร์ (lure):** คุม 35–37 °C (ใกล้ผิวคน) · **ตัดทันทีถ้า ≥ 40 °C หรืออ่าน DS18B20 ไม่ได้ (NaN)**
- ระวังน้ำยีสต์ (CO₂ lure) ห่างจากวงจร (safety ข้อ 4.3)

### Serial

- บรรทัดสรุปทุก 2 วิ + event ทันที (`>>> MOSQUITO detected`, `trap -> …`, `heater ON/OFF`, `fan stall?`)
- **สั่งเซอร์โวเองได้** (115200, line ending "Newline"): `o` = เปิด, `c` = ปิด, ตัวเลข 0–180 = มุม, 500–2500 = µs

---

## AI

| | ค่า |
|---|---|
| เครื่องมือ | **Edge Impulse** project `B1ngzu/MozTrap` (id 1167820) **clone จาก public project 66054 ของ Shankar-16 (BSD-3) — ต้องอ้างอิงในรายงาน** |
| ข้อมูล | ชุดเดิม ~10 นาที (เสียงยุง ~3 นาที ไม่ได้อัดผ่าน INMP441) + Noise ที่อัดเองด้วยมือถือ 2 รอบ (ปรบมือ, พูด, แอร์, เพลง) |
| DSP | MFE: frame 20 ms, 40 filters, FFT 256, low frequency 300 Hz, noise floor −52 dB · ทำบนบอร์ดด้วยไลบรารี Edge Impulse |
| Model | 1D CNN (conv 8 → 16, dropout 0.25), 100 epochs · int8 + EON · 2 class: Mosquito / Noise |
| บนบอร์ด | หน้าต่าง 1 วิ เลื่อน 0.5 วิ · dsp 28 + nn 66 = **94 ms** ต่อรอบ (งบ 500 ms) |

**ประวัติการเทรน**

| รอบ | Accuracy | Mosquito | Noise |
|---|---|---|---|
| 1 ข้อมูลเดิม | 94.7% | 89.0% | 100% |
| 2 + Noise อัดเอง | 93.8% | 86.3% | 97.8% |
| 3 + Noise ต่อเนื่อง (v1.0.6 ที่ใช้อยู่) | 91.0% | 78.1% | 97.8% |

**ปัญหาที่เจอและวิธีแก้ (ใช้ในรายงาน)**
1. **ESP-NN ทำให้โมเดลผิด:** ห้องเงียบได้ Mosquito 1.00 · ปิดด้วย `build_opt.h` (`-DEI_CLASSIFIER_TFLITE_ENABLE_ESP_NN=0`) เหลือ 0.02 · nn ช้าลงจาก 4 เป็น 66 ms แต่ยังอยู่ในงบ · **ต้องมี `build_opt.h` ข้าง `.ino` ที่ใช้โมเดลเสมอ**
2. **เสียงหึ่งแอร์/พัดลม:** high-pass 200 Hz (Butterworth อันดับ 4, กรองทีละ sample ใน task `audio`) ลดพื้นห้องเงียบจาก −45 เป็น −55.7 dBFS (~−11 dB) · ไม่ตัดช่วงเวลา ตัดเฉพาะความถี่ต่ำ
3. **detect ผิดจากเสียงพูด:** เพิ่มจาก 2 เป็น 4 รอบติดกัน
4. **ข้อมูลไม่สมดุล:** ยิ่งเติม Noise, Mosquito accuracy ยิ่งลด เพราะเสียงยุงมีน้อย

---

## ผลวัด (7 ธ.ค.)

| ตัววัด | ผล | วิธีวัด |
|---|---|---|
| Detection rate | 5 cm **20/20**, 10 cm **18/20**, 20 cm **0/20** | เปิดเสียงยุงจากมือถือ 20 ครั้งต่อระยะ ระดับเสียงเท่ากัน |
| False alarm | เงียบ 0, คนพูด 1, เพลง 1, แอร์/พัดลม 0 | 5 รอบต่อแบบ |
| Packet delivery | **623/658 seq = 94.7%** ใน 22 นาที | นับ seq จาก Serial gateway (18:03–18:25) |
| Gateway uptime | 22 นาทีไม่มี MQTT หลุด | Serial gateway |
| AI latency | 94 ms/รอบ | log บนบอร์ด |

ถ้าต้องการ mean/min/max และ latency cloud: `tools/metrics.py` (ต้องมี `SUPABASE_URL`, `SUPABASE_SERVICE_KEY` และ `MQTT_*` สำหรับ `--latency`)

---

## Test sketch (`tests/`)

| sketch | ใช้ทดสอบ |
|---|---|
| `fft_test`, `mic_test`, `mic_diag` | ไมค์ + FFT + ระดับเสียงก่อน/หลังฟิลเตอร์ |
| `ei_test`, `ei_selftest` | โมเดลบนบอร์ด · `ei_selftest` ใช้เช็กทุกครั้งที่ลงโมเดลใหม่ (จับบั๊ก ESP-NN ได้) |
| `mic_record` + `tools/record_wav.py` | อัดเสียงผ่าน INMP441 ไปเทรน (ยังไม่ได้ทดสอบ) |
| `servo_test` | หามุมฝา (ปิด 0° / เปิด 180°) |
| `fan_test` | พัดลม PWM + rpm |
| `heater_test`, `heater_free_test` | คุม/วัดอุณหภูมิแผ่นความร้อน |
| `ld2410_test` | radar |
| `scd40_test`, `gateway_i2c_test` | เซนเซอร์ I2C ของ gateway |

---

## เรื่องที่รู้แล้วแต่ยังไม่ได้แก้ (เขียนเป็นข้อจำกัด / future work)

- **เซอร์โวกระตุกหรือไม่ขยับเมื่อฮีตเตอร์เปิดอยู่:** ใช้ราง 5V ของ LM2596 ร่วมกัน ไฟตกตอนเซอร์โวเริ่มหมุน · ทางแก้: ปิดฮีตเตอร์ระหว่างรอบดัก, ใส่ C 10000 µF ใกล้เซอร์โว หรือแยกแหล่งจ่าย
- **node ต่อ gateway ช้าตอนบูต (~1–2 นาที):** node เริ่มที่ `ESPNOW_CHANNEL` ใน `node/secrets.h` แล้วสลับ channel ทุก 5 ครั้งที่หาย ถ้าตั้งให้ตรงกับ channel ของ Wi-Fi gateway จะต่อทันที
- **เปลี่ยน Wi-Fi ต้อง flash gateway ใหม่** (ค่าอยู่ใน `gateway/secrets.h`)
- ระยะจับยุงสั้น (≤ 10 cm) เพราะเสียงยุงในชุดเทรนน้อยและไม่ได้อัดผ่านไมค์จริง → อัดผ่าน `mic_record` แล้วเทรนเพิ่ม หรือเพิ่ม `GAIN`
- ยังไม่ได้ทดสอบกับยุงจริง, field test 24 ชม., failure test F1–F5 (`docs/FIELD_TEST.md`)

---

## ทำงานบน Mac

- arduino-cli: `/Applications/Arduino IDE.app/Contents/Resources/app/lib/backend/resources/arduino-cli`
- **node:** `/dev/cu.usbserial-A5069RR4` · FQBN `esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,CDCOnBoot=default`
- **gateway:** `/dev/cu.usbmodem1101` · FQBN `esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,CDCOnBoot=cdc` · MAC `D8:85:AC:D4:EA:30`
- **Serial Monitor ใน IDE เปิดค้างจะ upload ไม่ได้** (`Resource busy`) — ปิด IDE ก่อน
- ไลบรารี: esp32 core 3.3.12, OneWire, DallasTemperature, arduinoFFT, SparkFun SCD4x, BH1750, PubSubClient, ArduinoJson, MozTrap_inferencing 1.0.6 (`ai/audio/ei-moztrap-arduino-1.0.6.zip`)
