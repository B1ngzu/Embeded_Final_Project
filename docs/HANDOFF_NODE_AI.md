# MozTrap: Handoff งาน Node + AI (สถานะ ณ 6 ธ.ค. 2026 บ่าย)

> สำหรับ Claude Code หรือเพื่อนในทีมที่จะทำต่อ — อ่านไฟล์นี้ก่อน แล้วอ่าน `docs/HANDOFF.md` (ของ Chawanwat), `docs/AI_TESTING.md`, `docs/HEATER_WIRING.md` และ `ai/audio/README.md` ประกอบ

## ผู้ใช้และกฎการทำงาน

- ผู้ใช้คือ **Ken (นภา, GitHub `B1ngzu`)** — Embedded Developer ฝั่ง **Sensor Node + AI** รับผิดชอบ E1 (RTOS), E2 (ISR), E7 (on-device AI) และ AI ปิด loop (M4)
- ตอบ**ภาษาไทย สั้น ตรงประเด็น** ศัพท์เทคนิคใช้อังกฤษ · เรียกบอร์ดว่า **บอร์ด node / บอร์ด gateway** (ไม่ใช่ A / B)
- **ห้ามอ่าน ส่ง หรือ commit** `.env` และ `*/secrets.h` — ใช้ `secrets.example.h` แทน
- **commit / push เฉพาะเมื่อผู้ใช้สั่ง** ก่อน commit ทำ `docs/CHECKSHEET.md` ข้อ 8 ทุกครั้ง · **ห้ามใส่ `Co-Authored-By: Claude`** ใน commit
- **เขียนโค้ด:** บอก assumption ก่อน, เขียนเท่าที่จำเป็น, แก้เฉพาะจุด, ตั้งเกณฑ์ที่ตรวจได้แล้ววนจนผ่าน
- **ดีบัก:** repro ให้ได้ก่อน → หา fail path → พยายามล้มสมมติฐานก่อน → จดผลทุกรอบแล้วเทียบกัน
- ผู้ใช้ต้องอธิบายโค้ดของตัวเองได้ตอน Q&A รายคน — อธิบายเหตุผลเป็นภาษาคนเสมอ
- ไม่ต้องวางแผนให้รันทิ้งไว้ข้ามคืน (ผู้ใช้ไม่เสียบวงจรทิ้งไว้ตอนนอน)
- เรื่องไฟฟ้า ผู้ใช้อยากได้คำตอบที่ยืนยันได้ว่าปลอดภัย: บอกว่าอะไรแน่นอน อะไรยังไม่รู้ และให้ขั้นทดสอบที่จับปัญหาได้ก่อนจ่ายไฟ

---

## ⚠️ สิ่งที่ต้องรู้ก่อน

1. **branch:** `main` มี AI (merge 29 พ.ย.) + test 4 ตัว + เอกสารแผ่นความร้อน (cherry-pick 5 ธ.ค.) · **control task (พัดลม / เซอร์โว / ฮีตเตอร์ / TACH ISR) + log แบบใหม่ + มุมเซอร์โว อยู่บน `node-control` เท่านั้น** ยังไม่ merge เข้า `main` (รอทดสอบ closed loop ครบ) · merge ได้แบบไม่มี conflict
2. **ต้องมี `build_opt.h` ข้าง `.ino` ที่ใช้โมเดลเสมอ** — ปิด ESP-NN ถ้าหาย โมเดลจะตอบยุง 1.00 กับทุกอย่าง (ดู `ai/audio/README.md`)
3. โมเดลอยู่ใน repo ที่ **`ai/audio/ei-moztrap-arduino-1.0.6.zip`** — ลงด้วย Add .ZIP Library
4. **บอร์ด node ตอนนี้ (6 ธ.ค.) รัน `tests/scd40_test` อยู่** ไม่ใช่ `node/` — ก่อนทดสอบ closed loop ต้อง upload `node/` จาก `node-control` กลับ (compile ผ่านแล้ว)
5. **บอร์ดเป็นรุ่นเลียนแบบ** (`ESP32-23 2022-V1.3`) ไม่ใช่ DevKitC-1 แท้: **ขา 5Vin เป็นไฟเข้าอย่างเดียว ไม่มีไฟ USB ออกมา** (มี pad `IN-OUT` ไว้บัดกรีเชื่อม) → เซอร์โวและ LD2410C ต้องใช้ 5 V จาก LM2596 · ดูเลขที่พิมพ์ข้างขาบนบอร์ดแทนการนับขา

---

## สถานะงาน (5 ขั้นตามแผน TinyML ของทีม)

| ขั้น | งาน | สถานะ |
|---|---|---|
| 1 | FFT baseline | ✅ `tests/fft_test` |
| 2 | เก็บ dataset | 🔶 ข้อมูลสาธารณะ + Noise จากมือถือ · ยังไม่ได้อัดผ่าน INMP441 · เสียงยุงยังน้อย (~3 นาที) |
| 3 | เทรน Edge Impulse | ✅ v1.0.6 ใช้งานได้บนบอร์ด (หลังปิด ESP-NN) |
| 4 | ฝังโมเดลลง node | 🔶 ฟัง + AI + ส่ง `EV_DETECT` ✅ · control task บูตและรันบนบอร์ดแล้ว (ฮีตเตอร์สั่ง ON ตามอุณหภูมิจริง, เห็น state วน `CLOSING → SETTLING → LISTENING` 1 ครั้ง) · **ยังไม่ได้ทดสอบ closed loop ครบรอบกับพัดลม/เซอร์โว/ฮีตเตอร์จริงพร้อมกัน** |
| 5 | วัดผลใส่รายงาน | ⬜ ตารางเปล่ารออยู่ใน `docs/AI_TESTING.md` ส่วน D |

### ทดสอบฮาร์ดแวร์ทีละชิ้น (5–6 ธ.ค.)

| ชิ้น | ผล |
|---|---|
| AI + INMP441 | ✅ เงียบ ~0.02, dsp 28 + nn 66 ms, `drop 0` |
| DS18B20 | ✅ อ่านค่าจริง |
| เซอร์โว MG996R | ✅ ไฟจาก LM2596 · มุมฝาปิด 170° / เปิด 90° ใส่ใน `node.ino` แล้ว |
| SCD40 | ✅ เจอที่ 0x62, CO₂ ~615 ppm, 25.6 °C, RH 48 % (ทดสอบบนขา 15/16 ของบอร์ด node) |
| LM2596 | ✅ ตั้ง 5.0 V แล้ว (รุ่นมีจอ กดปุ่มสลับ IN/OUT) — **อย่าหมุนสกรูทองอีก** |
| LD2410C | ✅ **ย้ายมาบอร์ด node** (OUT → 8, TX → 9, RX ← 10, VCC จากราง 5V) · `ld2410_test` อ่านระยะได้ · `node.ino` อ่าน OUT ด้วย interrupt แล้วส่ง `presence` ไป gateway → dashboard · มีควันขึ้น 1 ครั้งตอนจ่ายไฟครั้งแรก (สาเหตุยังไม่ยืนยัน สงสัยสาย OUT− ของ LM2596 หรือ VCC/GND สลับ) แต่โมดูลและ ESP32 ยังใช้ได้ · ก่อนจ่ายไฟให้วัดราง 5V และเช็กขั้วทุกครั้ง |
| แผ่นความร้อน | ⬜ โค้ด + ผังพร้อม · **ต้องวัด R ของแผ่นก่อน** (ยังไม่รู้ว่าเป็นรุ่น 12 V) |
| พัดลม | ⬜ ยังไม่ได้ต่อ |
| BH1750 | ⬜ ยังไม่ได้ทดสอบเลย |

---

## ไฟล์ของงาน node + AI

| ไฟล์ | คืออะไร | สถานะ |
|---|---|---|
| `node/node.ino` + `build_opt.h` | firmware โหนด (ดูด้านล่าง) | ✅ AI ทดสอบแล้ว · control task 🔶 |
| `ai/audio/` | โมเดล zip + วิธีลง | ✅ |
| `tests/fft_test` | FFT → `peak_hz`, `mosq_ratio` | ✅ |
| `tests/ei_test` + `build_opt.h` | โมเดลอย่างเดียว พิมพ์คะแนน + `dbfs` + `peak` | ⚠️ แก้แล้ว ยังไม่ได้รันหลังแก้ |
| `tests/ei_selftest` | ให้โมเดลทายเสียงสังเคราะห์ (เงียบ/ซ่า/โทน) — **ใช้เช็กทุกครั้งที่ลงโมเดลใหม่** | ✅ ตัวนี้จับบั๊ก ESP-NN ได้ |
| `tests/mic_diag` | ระดับเสียงก่อน/หลังฟิลเตอร์ 200 Hz ทุก 0.25 วิ | ✅ |
| `tests/mic_record` + `tools/record_wav.py` | อัดเสียง 5 วิในบอร์ด → ส่ง base64 ที่ 115200 → WAV | ⚠️ ยังไม่ได้ทดสอบ |
| `tests/servo_test` | พิมพ์มุม 0–180 หรือ pulse 500–2500 µs ใน Serial · บูตที่ 0° · เตือน BROWNOUT | ✅ ใช้หามุมฝาแล้ว |
| `tests/scd40_test` | I2C scan + CO₂ / อุณหภูมิ / RH ทุก 5 วิ (ขา 15/16 แบบ gateway) | ✅ |
| `tests/ld2410_test` | ขา OUT + แกะเฟรม UART (ระยะ/พลังงาน) ขา 17/18/8 แบบ gateway | ⬜ ยังไม่ได้รัน |
| `tests/heater_test` | คุม 35–37 °C · ตัดที่ 40 °C / ไม่มีเซนเซอร์ · บูตปิด พิมพ์ `h` เพื่อเริ่ม · ตัดถ้าเปิด 90 วิแล้วไม่ขึ้น 1 °C | ⬜ ยังไม่ได้รัน |
| `docs/HEATER_WIRING.md` + `docs/heater-wiring-3d.html` | ผังต่อแผ่นความร้อน + ขั้นทดสอบ A–D | |
| `docs/AI_TESTING.md` | คู่มือทดสอบ A–D | |
| `docs/OVERNIGHT_REPORT.md` | บันทึกการไล่หาบั๊ก 23–25 พ.ย. | |

หน้า 3D วิธีต่อสาย (ลิงก์ claude.ai ส่วนตัวของ Ken ต้องกด Share ก่อนเพื่อนถึงจะเปิดได้): พัดลม, เซอร์โว, แผ่นความร้อน, LD2410C · ตัวแผ่นความร้อนอยู่ใน repo ที่ `docs/heater-wiring-3d.html`

### `node/node.ino` (บน `node-control`)

4 FreeRTOS task (บน `main` ยังมี 3 ตัว ไม่มี `control`) + ISR:

| Task | Core | Prio | หน้าที่ |
|---|---|---|---|
| `audio` | 1 | 4 | I2S → **high-pass 200 Hz** (Butterworth อันดับ 4) → 16-bit × `GAIN` → stream buffer · dBFS ทุก 0.5 วิ |
| `control` | 0 | 3 | state machine ฝา/พัดลม + ฮีตเตอร์ + อ่าน DS18B20 ทุก 1 วิ + RPM จาก TACH · prio สูงกว่า inference เพื่อให้ตัดฮีตเตอร์ได้ทันที |
| `inference` | 1 | 2 | ทุก 0.5 วิ `run_classifier_continuous()` (slices = 2) → Mosquito > 0.8 สองครั้งติด = detect, cooldown 10 วิ → event group + queue · **นับเฉพาะตอน `BIT_LISTEN` set** (พัดลมเงียบ) |
| `comms` | 0 | 1 | detect → `EV_DETECT` ทันที / ทุก 2 วิ telemetry · ACK + retry 3 ครั้ง · สลับ channel เมื่อหาย 5 ครั้งติด · พิมพ์บรรทัดสรุป |

- **state machine** (`control`): `LISTENING` → เจอยุง → `OPENING` (เปิดฝา 400 ms) → `SUCKING` (พัดลม 100% 10 วิ) → `CLOSING` (ปิดฝาตอนพัดลมยังหมุน ยุงค้างในห้องดัก 400 ms) → `SETTLING` (พัดลมปิด รอ 1 วิ) → `LISTENING`
- **event group `trapEvents`**: `BIT_LISTEN` (control set = เงียบพอให้นับผล) · `BIT_MOSQUITO` (inference set = เจอยุง)
- **TACH ISR** `onTach()` นับขาลง (2 พัลส์/รอบ) → RPM ทุก 1 วิ · ดูดเกิน 3 วิแล้ว < 300 rpm → log `fan stall?`
- **ฮีตเตอร์**: เปิด < 35 °C ปิด > 37 °C · **ปิดทันทีถ้าอ่าน DS18B20 ไม่ได้ หรือ ≥ 40 °C** · `LURE_DEFAULT_ON 1` จึงเปิดตั้งแต่บูต
- **เซอร์โว:** `SERVO_CLOSED_US 2388` (~170°), `SERVO_OPEN_US 1500` (~90°) หาด้วย `servo_test` แล้ว · ตอนบูตแขนจะไปมุมปิดทันที
- **พัดลม:** `FAN_PWM_INVERTED 1` = ต่อขา PWM ผ่าน IRLZ44N แบบ open-drain (ทาง A ในหน้า 3D พัดลม) · ถ้าต่อตรงต้องเป็น 0 · **ยังไม่ได้ยืนยันกับของจริง**
- บูตมา: ฮีตเตอร์ปิด พัดลมปิด ฝาปิด ก่อนสร้าง task
- **Serial (5 ธ.ค.):** บรรทัดสรุป 1 บรรทัดทุกครั้งที่ส่ง telemetry + บรรทัด event ทันที (`>>> MOSQUITO detected`, `trap -> …`, `heater ON/OFF`, `fan stall?`, `ESP-NOW channel -> N`) · ตั้ง `LOG_INFERENCE 1` ถ้าอยากเห็นคะแนนทุก 0.5 วิแบบเดิม
  ```text
  [   12.0s] LISTENING  mosq 0.02 (max 0.05)   -58.6 dBFS  25.8 C  heater ON   fan    0 rpm  gw LOST 0/6  drop 0
  ```
  ไม่มี gateway รอบจะห่าง ~2.8 วิ (รอ ACK 3 × 250 ms) · `max` = คะแนนสูงสุดในรอบนั้น · ตอนไม่ได้ฟังขึ้น `mosq -- (paused)`
- `logLine()` + mutex `logLock` — ทุก task พิมพ์ Serial ทีละบรรทัด
- ฟิลเตอร์ 200 Hz ตัดเสียงหึ่งแอร์ — โค้ดชุดเดียวกันอยู่ใน `node`, `ei_test`, `mic_record`, `mic_diag` ต้องแก้ให้ตรงกันทุกที่
- ไม่ได้แก้ `msg.h` / `gateway.ino` — gateway กับ dashboard ใช้ได้เลย

---

## สิ่งที่เรียนรู้ (สำคัญสำหรับรายงาน + Q&A)

1. **ESP-NN ทำให้โมเดลบนบอร์ดผิด** — ความเงียบสนิทได้ Mosquito 1.00, ปิดแล้วได้ 0.02 · ไม่ได้หาต่อว่าผิดที่ kernel ไหน
2. **ไมค์ต่อถูก** แต่**เสียงหึ่งแอร์ดังกว่าเสียงพูดเกือบ 20 dB** → ฟิลเตอร์ 200 Hz แก้ได้ (เงียบ −45 → −56 dBFS)
3. **MFE ใน Edge Impulse ตั้ง low frequency 300 Hz** อยู่แล้ว — เสียงหึ่งแอร์ไม่ได้กวนโมเดลโดยตรง
4. **Serial ส่งข้อมูลเดิมซ้ำไม่หยุด** — เจอทั้งตอนส่งดิบ 921600 และ (6 ธ.ค.) ตอนเปิดพอร์ตอ่าน 115200 ซ้ำโดยไม่ reset บอร์ด (ทั้ง pyserial และ perl) · reset บอร์ดก่อนอ่านแล้วปกติ · สาเหตุยังไม่รู้ (ฝั่งบอร์ดหรือชิป FTDI) · วิธีเลี่ยง: กด RST หลังเปิด Serial Monitor
5. **โมเดลเคยเรียนทางลัด** "เสียงดัง = ยุง" แล้ว "พลังงานต่อเนื่องช่วง 300–1000 Hz = ยุง" → เติม Noise แก้ได้บางส่วน แต่ยิ่งเติม Noise ยุงยิ่งทายถูกน้อยลง (ข้อมูลไม่สมดุล)
6. **MG996R ใช้ไฟจาก USB ไม่ได้** — กินกระแสตอนเริ่มหมุน ~1 A (ติดขัด ~2.5 A) เกินที่ USB จ่าย · และขา 5Vin ของบอร์ดรุ่นนี้ไม่มีไฟออกอยู่แล้ว เซอร์โวจึงไม่ขยับเลยจนย้ายไป LM2596

---

## ฮาร์ดแวร์

| บอร์ด | MAC | หมายเหตุ |
|---|---|---|
| **node** | `d8:85:ac:d5:07:5c` | เสียบช่อง **COM** · Windows = COM5 · Mac = `/dev/cu.usbserial-A5069RR4` · `CDCOnBoot=default` |
| **gateway** | `d8:85:ac:d4:ea:30` | Chawanwat flash ไว้ (`CDCOnBoot=cdc` → log ออกช่อง USB) · อ่าน SCD40/BH1750 (I2C 15/16) และ LD2410C OUT (ขา 8) อยู่แล้ว |

**ขาของบอร์ด node:** INMP441 SCK/WS/SD → 4/5/6 · DS18B20 → 7 · พัดลม PWM → 15 (ผ่าน IRLZ44N), TACH → 16 (+4.7k ไป **3V3**) · เซอร์โว → 17 · IRLZ44N ฮีตเตอร์ → 18 (+4.7k Gate→GND)

**ของที่สั่งมาจริง (ต่างจาก README):**
- แจ็ค DC ตัวเมีย **แบบมีสายแดง/ดำ** ไม่ใช่แบบขันน็อต (มีตัวผู้มาด้วย 1 ตัว ไม่ได้ใช้)
- LM2596 **รุ่นมีจอ ปรับแรงดันได้** (ไม่ได้ล็อก 5 V) — ตั้ง 5.0 V ตอนยังไม่ต่อโหลด
- IRLZ44N 10 ตัว · R 4.7k 20 ตัว · C 10000 µF **35 V** (ขาสั้นแบบ snap-in เสียบบอร์ดทดลองไม่ลง ยังไม่จำเป็น)
- แผ่นความร้อน 39×12 mm **สายซิลิโคนลวดฝอย** ต้องปอกแล้วพันกับปลาย jumper + เทปพันสายไฟ (ห้ามเทปฟอยล์) · ยังไม่รู้ว่าเป็นรุ่น 5/12/24 V
- ไม่ได้สั่ง: ตะแกรงครอบพัดลม (README ข้อ safety ต้องการ), มัลติมิเตอร์

**ไฟ:** อะแดปเตอร์ 12 V → แจ็ค → ขั้ว IN ของ LM2596 · ขั้ว IN+ ใช้เป็นจุดต่อ 12 V ให้พัดลมขา 2 และแผ่นความร้อนด้วย (12 V ไม่ผ่านบอร์ดทดลอง) · IN− ต่อเข้าราง GND ให้ร่วมกับ ESP32 · OUT 5 V → เซอร์โว (และ LD2410C ถ้าย้ายมา node) · ESP32 ใช้ไฟจาก USB เสมอ ห้ามต่อ 5 V ของ LM2596 เข้าขา 5Vin ตอนเสียบ USB

---

## บั๊ก / เรื่องค้าง

- **LD2410C ย้ายมา node แล้ว (6 ธ.ค.)** → `msg.h` มีช่อง `presence` เพิ่ม (ขนาด struct เปลี่ยน) **ต้อง flash ใหม่ทั้งบอร์ด node และบอร์ด gateway พร้อมกัน** ถ้า flash แค่ฝั่งเดียว gateway จะทิ้งข้อความจาก node ทั้งหมด (`len != sizeof(Msg)`) · flash gateway ต้องใช้ `gateway/secrets.h` ที่ถูกต้อง (ยืนยันกับ Chawanwat) · dashboard ย้ายการ์ด Presence ไปกลุ่ม node แล้ว · M1 ยังผ่าน (node 3, gateway 2)
- **ทดสอบเซนเซอร์ของ gateway ที่บอร์ด gateway เลย** — ไม่ต้อง flash โค้ดทดสอบ `gateway.ino` พิมพ์ `BH1750 ok  SCD40 ok` ตอนบูต และส่ง `co2_ppm`, `lux`, `presence` ทุก 5 วิเมื่อต่อ hotspot ได้ (การทดสอบบนบอร์ด node ทำให้ขา 15–18 ชนกับพัดลม/เซอร์โว/ฮีตเตอร์)
- **gateway ทิ้งข้อความทั้งหมดหลัง node รีบูต** (seq เริ่ม 1 ใหม่ แต่ `isDuplicate()` จำค่าเดิม) — ไฟล์ของ Chawanwat · ระหว่างนี้รีเซ็ตบอร์ด gateway ทุกครั้งที่รีเซ็ตบอร์ด node
- `gateway/secrets.h` บน Mac มีไฟล์แต่ยังไม่รู้ว่าค่าถูกไหม — **อย่า flash ทับบอร์ด gateway** จนกว่าจะยืนยันกับ Chawanwat
- gateway ยังไม่มี store-and-forward และคำสั่ง lure กลับไป node
- repo เป็น **private** — ต้องเปิด public หรือเชิญ TA ก่อนส่ง 8 ธ.ค. (M8)
- เสียงยุงในข้อมูลเทรนน้อย และยังไม่ได้อัดผ่านไมค์จริง
- บน Mac ยังเหลือ: stash `ei_test FFT print (Mac, not on Windows)` (จาก `node-tinyml` เก่า น่าจะซ้ำกับของใหม่) และไฟล์ HTML ที่ดาวน์โหลดไว้ใน `docs/` 3 ไฟล์ ยังไม่ได้ commit

---

## ทำงานบน Mac

- repo: `~/Developer/Personal/Embeded_Final_Project` (ไม่ใช่ path ใน `docs/HANDOFF.md`)
- arduino-cli ที่มากับ IDE: `/Applications/Arduino IDE.app/Contents/Resources/app/lib/backend/resources/arduino-cli` — ใช้ core และไลบรารีชุดเดียวกับ IDE (`~/Library/Arduino15`, `~/Documents/Arduino/libraries`)
- ลงไว้แล้ว: esp32 core **3.3.12**, OneWire, DallasTemperature, arduinoFFT, SparkFun SCD4x, BH1750, PubSubClient, ArduinoJson, MozTrap_inferencing 1.0.6
- FQBN บอร์ด node: `esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,CDCOnBoot=default` · `node/` compile รอบแรก ~1 นาทีบน Mac (flash 76 %)
- **Serial Monitor ใน IDE เปิดค้างจะ upload ไม่ได้** (พอร์ตถูก `serial-monitor` จอง) — ปิดก่อนทุกครั้ง
- อ่าน Serial จาก terminal: reset บอร์ดก่อน (`esptool --after hard-reset chip-id` หรือกด RST) แล้วค่อยเปิดพอร์ต ไม่งั้นอาจได้ข้อความซ้ำ
- `node/secrets.h` และ `gateway/secrets.h` มีบน Mac แล้ว (ไม่อยู่ใน git)

## ทดสอบที่เหลือ (ต่อทีละชิ้น upload แล้วดู Serial ก่อนต่อชิ้นต่อไป)

1. **LD2410C** — ✅ ต่อแล้ว · เหลือทดสอบเดินออกห่าง 10–20 วิต้องได้ `out:0` และทดสอบผ่าน dashboard หลัง flash ทั้งสองบอร์ด
2. **แผ่นความร้อน** — ทำตาม `docs/HEATER_WIRING.md` ขั้น A–D · วัด R ก่อน (กำลังที่ 12 V = 144 ÷ R ต้องไม่เกิน ~6 W)
3. **พัดลม** (PWM 15 ผ่าน IRLZ44N, TACH 16) — upload `node/` แล้วเปิดเสียงยุง: `LISTENING` พัดลมหยุด, `SUCKING` หมุนแรง ~10 วิ, บรรทัดสรุปขึ้น rpm หลายร้อย · ถ้ากลับด้าน แก้ `FAN_PWM_INVERTED`
4. **closed loop ครบ** (พัดลม + เซอร์โว + ฮีตเตอร์บนบอร์ด node) แล้วอัดคลิป M4 · ผ่านแล้ว merge `node-control` เข้า `main`

## ขั้นต่อไป (หลังทดสอบครบ)

1. ประกอบ 2 บอร์ดตามตำแหน่งจริง แล้วเช็ก node → gateway → cloud → dashboard
2. วัดผลส่วน D ของ `docs/AI_TESTING.md`
3. (ถ้ามีเวลา) `tests/mic_record` → อัดเสียงผ่าน INMP441 → เทรนใหม่
4. คุยกับ Chawanwat: บั๊ก `isDuplicate()`, LD2410C, งาน 2 (FFT fields ใน `msg.h`)

## Milestone

| ภายใน | งาน |
|---|---|
| 3 ธ.ค. | control task + ISR (โค้ดเสร็จ ✅) |
| 5 ธ.ค. | ทดสอบทีละชิ้น: เซอร์โว ✅ SCD40 ✅ |
| 6 ธ.ค. | LD2410C, แผ่นความร้อน, พัดลม |
| 7 ธ.ค. | closed loop ครบ + ประกอบ 2 บอร์ด + วัดผล + อัดคลิป |
| **8 ธ.ค.** | **Final presentation + demo** |
