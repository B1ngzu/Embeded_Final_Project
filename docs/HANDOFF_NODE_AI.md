# MozTrap: Handoff งาน Node + AI (สถานะ ณ 4 ธ.ค. 2026)

> สำหรับ Claude Code หรือเพื่อนในทีมที่จะทำต่อ — อ่านไฟล์นี้ก่อน แล้วอ่าน `docs/HANDOFF.md` (ของ Chawanwat), `docs/AI_TESTING.md` และ `ai/audio/README.md` ประกอบ

## ผู้ใช้และกฎการทำงาน

- ผู้ใช้คือ **Ken (นภา, GitHub `B1ngzu`)** — Embedded Developer ฝั่ง **Sensor Node + AI** รับผิดชอบ E1 (RTOS), E2 (ISR), E7 (on-device AI) และ AI ปิด loop (M4)
- ตอบ**ภาษาไทย สั้น ตรงประเด็น** ศัพท์เทคนิคใช้อังกฤษ · เรียกบอร์ดว่า **บอร์ด node / บอร์ด gateway** (ไม่ใช่ A / B)
- **ห้ามอ่าน ส่ง หรือ commit** `.env` และ `*/secrets.h` — ใช้ `secrets.example.h` แทน
- **commit / push เฉพาะเมื่อผู้ใช้สั่ง** ก่อน commit ทำ `docs/CHECKSHEET.md` ข้อ 8 ทุกครั้ง · **ห้ามใส่ `Co-Authored-By: Claude`** ใน commit
- **เขียนโค้ด:** บอก assumption ก่อน, เขียนเท่าที่จำเป็น, แก้เฉพาะจุด, ตั้งเกณฑ์ที่ตรวจได้แล้ววนจนผ่าน
- **ดีบัก:** repro ให้ได้ก่อน → หา fail path → พยายามล้มสมมติฐานก่อน → จดผลทุกรอบแล้วเทียบกัน
- ผู้ใช้ต้องอธิบายโค้ดของตัวเองได้ตอน Q&A รายคน — อธิบายเหตุผลเป็นภาษาคนเสมอ
- ไม่ต้องวางแผนให้รันทิ้งไว้ข้ามคืน (ผู้ใช้ไม่เสียบวงจรทิ้งไว้ตอนนอน)

---

## ⚠️ สิ่งที่ต้องรู้ก่อน

1. **merge เข้า `main` แล้ว (29 พ.ย.)** — `node/node.ino` บน `main` คือตัวที่มี AI แล้ว ไม่ใช่ตัวเดิมที่ใช้อัดคลิป checkpoint
2. **ต้องมี `build_opt.h` ข้าง `.ino` ที่ใช้โมเดลเสมอ** — ปิด ESP-NN ถ้าหาย โมเดลจะตอบยุง 1.00 กับทุกอย่าง (ดู `ai/audio/README.md`)
3. โมเดลอยู่ใน repo แล้วที่ **`ai/audio/ei-moztrap-arduino-1.0.6.zip`** — ลงด้วย Add .ZIP Library
4. **AI บนบอร์ดใช้งานได้แล้ว (29 พ.ย.)** — เงียบ/พูด/ปรบมือไม่ตรวจผิด, เปิดเสียงยุงจ่อไมค์ขึ้น `MOSQUITO detected` (ผู้ใช้ทดสอบเอง "พอได้อยู่")
5. **control task (พัดลม / เซอร์โว / ฮีตเตอร์ / TACH ISR) อยู่บน branch `node-control`** (commit `08fcbf1`) — compile ผ่าน แต่**ยังไม่เคยรันกับฮาร์ดแวร์จริง** ยังไม่ merge เข้า `main` · ขั้นตอนลองของจริงอยู่ในหัวข้อ "วันต่อวงจร" ด้านล่าง

---

## สถานะงาน (5 ขั้นตามแผน TinyML ของทีม)

| ขั้น | งาน | สถานะ |
|---|---|---|
| 1 | FFT baseline | ✅ `tests/fft_test` |
| 2 | เก็บ dataset | 🔶 ข้อมูลสาธารณะ + Noise จากมือถือ · ยังไม่ได้อัดผ่าน INMP441 · เสียงยุงยังน้อย (~3 นาที) |
| 3 | เทรน Edge Impulse | ✅ v1.0.6 ใช้งานได้บนบอร์ด (หลังปิด ESP-NN) |
| 4 | ฝังโมเดลลง node | 🔶 ฟัง + AI + ส่ง `EV_DETECT` ✅ · พัดลม / เซอร์โว / ฮีตเตอร์ / ISR เขียนแล้วบน `node-control` **ยังไม่ได้ลองกับของจริง** |
| 5 | วัดผลใส่รายงาน | ⬜ ตารางเปล่ารออยู่ใน `docs/AI_TESTING.md` ส่วน D |

---

## ไฟล์ของงาน node + AI

| ไฟล์ | คืออะไร | สถานะ |
|---|---|---|
| `node/node.ino` + `build_opt.h` | firmware โหนด (ดูด้านล่าง) | ✅ ทดสอบบนบอร์ดแล้ว |
| `ai/audio/` | โมเดล zip + วิธีลง | ✅ |
| `tests/fft_test` | FFT → `peak_hz`, `mosq_ratio` | ✅ |
| `tests/ei_test` + `build_opt.h` | โมเดลอย่างเดียว พิมพ์คะแนน + `dbfs` + `peak` | ⚠️ แก้แล้ว ยังไม่ได้รันหลังแก้ |
| `tests/ei_selftest` | ให้โมเดลทายเสียงสังเคราะห์ (เงียบ/ซ่า/โทน) — **ใช้เช็กทุกครั้งที่ลงโมเดลใหม่** | ✅ ตัวนี้จับบั๊ก ESP-NN ได้ |
| `tests/mic_diag` | ระดับเสียงก่อน/หลังฟิลเตอร์ 200 Hz ทุก 0.25 วิ | ✅ |
| `tests/mic_record` + `tools/record_wav.py` | อัดเสียง 5 วิในบอร์ด → ส่ง base64 ที่ 115200 → WAV | ⚠️ เวอร์ชันนี้ยังไม่ได้ทดสอบ |
| `docs/AI_TESTING.md` | คู่มือทดสอบ A–D | |
| `docs/OVERNIGHT_REPORT.md` | บันทึกการไล่หาบั๊ก 23–25 พ.ย. | |

### `node/node.ino`

4 FreeRTOS task (บน `node-control`; บน `main` ยังมี 3 ตัว ไม่มี `control`) + ISR:

| Task | Core | Prio | หน้าที่ |
|---|---|---|---|
| `audio` | 1 | 4 | I2S → **high-pass 200 Hz** (Butterworth อันดับ 4) → 16-bit × `GAIN` → stream buffer · dBFS ทุก 0.5 วิ |
| `control` | 0 | 3 | state machine ฝา/พัดลม + ฮีตเตอร์ + อ่าน DS18B20 ทุก 1 วิ + RPM จาก TACH · prio สูงกว่า inference เพื่อให้ตัดฮีตเตอร์ได้ทันที |
| `inference` | 1 | 2 | ทุก 0.5 วิ `run_classifier_continuous()` (slices = 2) → Mosquito > 0.8 สองครั้งติด = detect, cooldown 10 วิ → event group + queue · **นับเฉพาะตอน `BIT_LISTEN` set** (พัดลมเงียบ) |
| `comms` | 0 | 1 | detect → `EV_DETECT` ทันที / ทุก 2 วิ telemetry · ACK + retry 3 ครั้ง · สลับ channel เมื่อหาย 5 ครั้งติด |

- **state machine** (`control`): `LISTENING` → เจอยุง → `OPENING` (เปิดฝา 400 ms) → `SUCKING` (พัดลม 100% 10 วิ) → `CLOSING` (ปิดฝาตอนพัดลมยังหมุน ยุงค้างในห้องดัก 400 ms) → `SETTLING` (พัดลมปิด รอ 1 วิ) → `LISTENING` · log ขึ้น `trap -> <STATE>` ทุกครั้งที่เปลี่ยน
- **event group `trapEvents`**: `BIT_LISTEN` (control set = เงียบพอให้นับผล) · `BIT_MOSQUITO` (inference set = เจอยุง)
- **TACH ISR** `onTach()` นับขาลง (2 พัลส์/รอบ) → RPM ทุก 1 วิ · ดูดเกิน 3 วิแล้ว < 300 rpm → log `fan stall?`
- **ฮีตเตอร์**: เปิด < 35 °C ปิด > 37 °C · **ปิดทันทีถ้าอ่าน DS18B20 ไม่ได้ หรือ ≥ 40 °C** · log `heater ON/OFF`
- บูตมา: ฮีตเตอร์ปิด พัดลมปิด ฝาปิด ก่อนสร้าง task
- ค่าที่ต้องปรับกับของจริงมีคำว่า `CHECK` ใน define: `FAN_PWM_INVERTED`, `SERVO_CLOSED_US`, `SERVO_OPEN_US`
- `logLine()` + mutex `logLock` — ทุก task พิมพ์ Serial ทีละบรรทัด (เคยตีกัน)
- ฟิลเตอร์ 200 Hz ตัดเสียงหึ่งแอร์ (<100 Hz) ที่เคยกินพลังงาน >90% ของสัญญาณ — โค้ดชุดเดียวกันอยู่ใน `node`, `ei_test`, `mic_record`, `mic_diag` ต้องแก้ให้ตรงกันทุกที่
- ไม่ได้แก้ `msg.h` / `gateway.ino` — gateway กับ dashboard ใช้ได้เลย
- เวลาบนบอร์ด: dsp ~28 ms + nn ~66 ms ต่อรอบ 500 ms, `audio dropped` = 0

---

## สิ่งที่เรียนรู้ (สำคัญสำหรับรายงาน + Q&A)

1. **ESP-NN ทำให้โมเดลบนบอร์ดผิด** — ความเงียบสนิท (ศูนย์ล้วน) ได้ Mosquito 1.00, ปิดแล้วได้ 0.02 · ไม่ได้หาต่อว่าผิดที่ kernel ไหน
2. **ไมค์ต่อถูก** (ช่องขวาเป็น 0, ปรบมือขึ้นถึง −16 dBFS) แต่**เสียงหึ่งแอร์ดังกว่าเสียงพูดเกือบ 20 dB** → ฟิลเตอร์ 200 Hz แก้ได้ (เงียบ −45 → −56 dBFS)
3. **MFE ใน Edge Impulse ตั้ง low frequency 300 Hz** อยู่แล้ว — เสียงหึ่งแอร์ไม่ได้กวนโมเดลโดยตรง
4. **การส่งข้อมูลดิบ 921600 baud บนบอร์ดนี้บางครั้งค้างแล้วส่งข้อมูลเดิมซ้ำไม่หยุด** — สาเหตุยังไม่รู้ จึงเปลี่ยนตัวอัดเสียงเป็นอัดในบอร์ดก่อนแล้วส่งเป็นตัวหนังสือ 115200
5. **โมเดลเคยเรียนทางลัด** "เสียงดัง = ยุง" แล้ว "พลังงานต่อเนื่องช่วง 300–1000 Hz = ยุง" → เติม Noise ที่ดังและต่อเนื่องแก้ได้บางส่วน แต่ยิ่งเติม Noise ยุงยิ่งทายถูกน้อยลง (ข้อมูลไม่สมดุล)

---

## ฮาร์ดแวร์

| บอร์ด | MAC | หมายเหตุ |
|---|---|---|
| **node** | `d8:85:ac:d5:07:5c` | INMP441 + DS18B20 ต่อแล้ว · ช่อง COM = COM5 (FTDI), ช่อง USB = COM6 · ตอนนี้มี `node.ino` (ปิด ESP-NN) แต่ใช้ secrets ตัวอย่าง → ส่งหา gateway ไม่ได้ ต้อง upload จากโฟลเดอร์ `node/` ที่มี `secrets.h` จริงถ้าจะต่อ gateway |
| **gateway** | `d8:85:ac:d4:ea:30` | Chawanwat flash ไว้ (`CDCOnBoot=cdc` → log ออกช่อง USB) |

ขาที่ทีมกำหนด (ยังไม่ได้ต่อจริง): พัดลม PWM → GPIO15, TACH → GPIO16, เซอร์โว MG996R → GPIO17, ฮีตเตอร์ IRLZ44N → GPIO18, DS18B20 → GPIO7

---

## เพื่อนต้องทำอะไรถึงจะใช้งานได้

1. `git pull` บน `main`
2. ลงโมเดลจาก `ai/audio/ei-moztrap-arduino-1.0.6.zip` (Add .ZIP Library)
3. arduinoFFT ถ้าจะใช้ `tests/fft_test`
4. `pip install -r requirements.txt` ถ้าจะใช้ `tools/record_wav.py` (เพิ่ม pyserial)
5. คอมไพล์ครั้งแรก 10–20 นาที

---

## บั๊ก / เรื่องค้าง

- **gateway ทิ้งข้อความทั้งหมดหลัง node รีบูต** (seq เริ่ม 1 ใหม่ แต่ `isDuplicate()` จำค่าเดิม) — ไฟล์ของ Chawanwat · ระหว่างนี้รีเซ็ตบอร์ด gateway ทุกครั้งที่รีเซ็ตบอร์ด node
- gateway ยังไม่มี store-and-forward และคำสั่ง lure กลับไป node
- repo เป็น **private** — ต้องเปิด public หรือเชิญ TA ก่อนส่ง 8 ธ.ค. (M8)
- เสียงยุงในข้อมูลเทรนน้อย และยังไม่ได้อัดผ่านไมค์จริง

---

## ทำงานบน Mac

repo บน Mac อยู่ที่ `~/Documents/01_Uni/EMBED/Embed_finalproject` (ดู `docs/HANDOFF.md`)

1. `git fetch && git checkout node-control && git pull`
2. **`node/secrets.h` และ `gateway/secrets.h` ไม่อยู่ใน git** — ถ้าบน Mac ยังไม่มี ให้ copy จาก `secrets.example.h` แล้วกรอกเอง (Wi-Fi, MAC ของ gateway)
3. Arduino IDE 2.3.x + esp32 core **3.3.x** (ต้อง 3.x เพราะใช้ `ESP_I2S.h`) + ไลบรารี OneWire, DallasTemperature + โมเดลจาก `ai/audio/ei-moztrap-arduino-1.0.6.zip`
4. **compile `node/node.ino` ให้ผ่านสักรอบก่อนไปต่อวงจร** — รอบแรก 10–20 นาที รอบต่อไปเร็ว
5. Board = ESP32S3 Dev Module, PSRAM = OPI, Flash 16MB · บอร์ด node เสียบช่อง **COM** (`/dev/cu.usbserial-*`, CDC On Boot = Disabled) · Serial Monitor 115200

## วันต่อวงจร (ทดสอบ control task ทีละชิ้น)

ต่อทีละชิ้น upload แล้วดู Serial ก่อนต่อชิ้นต่อไป · ทริกเกอร์ด้วยการเปิดเสียงยุงจากมือถือจ่อไมค์ → ต้องเห็น `>>> MOSQUITO detected` แล้ว `trap -> OPENING … SUCKING … CLOSING … SETTLING … LISTENING`

1. **ยังไม่ต่ออะไรเพิ่ม** — upload `node-control` เช็กว่า AI ยังทำงานเหมือนเดิม และเห็น state วนครบ
2. **พัดลม** (PWM GPIO15, TACH GPIO16 + pull-up 4.7k ไป **3V3** ห้าม 5V) — ถ้าพัดลมหมุนแรงตอน `LISTENING` แต่เบาตอน `SUCKING` = กลับขั้ว → แก้ `FAN_PWM_INVERTED` · ตอน `SUCKING` ต้องไม่มี `fan stall?` · ถ้าสั่ง 0% แล้วพัดลมยังหมุนเบา ๆ จนไมค์ได้ยิน ต้องเพิ่ม MOSFET ตัดไฟพัดลม
3. **เซอร์โว** (GPIO17, ไฟ 5V จาก LM2596 **GND ต่อร่วมกับบอร์ด**) — ปรับ `SERVO_CLOSED_US` / `SERVO_OPEN_US` (เริ่ม 1000 / 2000, ช่วงปลอดภัย 500–2500) ให้ฝาปิดสนิทและเปิดสุดโดยเซอร์โวไม่ครางค้าง
4. **ฮีตเตอร์** (IRLZ44N GPIO18 + R 4.7k gate→GND, DS18B20 แปะติดฟิล์ม) — ต้องเห็น `heater ON` ตอน < 35 °C และ `heater OFF` ที่ 37 °C · ลองดึงสาย DS18B20 ออก → ต้องขึ้น `heater OFF` ภายใน ~1 วิ
5. เสร็จแล้วอัดคลิป closed loop (M4) ไว้ใช้ตอน demo · ถ้าใช้ได้ merge `node-control` เข้า `main`

## ขั้นต่อไป (เรียงตามลำดับ)

1. ลอง control task กับของจริงตามหัวข้อด้านบน
2. ทดสอบ `tests/mic_record` ตัวใหม่ → อัด Noise ห้องจริง + เสียงยุงจากลำโพงผ่าน INMP441 → เทรนใหม่
3. วัดผลส่วน D ของ `docs/AI_TESTING.md`
4. คุยกับ Chawanwat เรื่องงาน 2 (FFT fields ใน `msg.h`) — ต้องแก้ทั้งสองฝั่งพร้อมกัน

## Milestone

| ภายใน | งาน |
|---|---|
| 3 ธ.ค. | control task + ISR (โค้ดเสร็จ ✅) |
| 5 ธ.ค. | ต่อวงจร + ทดสอบ closed loop กับของจริง |
| 6 ธ.ค. | วัดผลครบ |
| **8 ธ.ค.** | **Final presentation + demo** |
