# MozTrap: Handoff งาน Node + AI (สถานะ ณ 21 พ.ย. 2026)

> สำหรับ Claude Code บนเครื่องใหม่ — อ่านไฟล์นี้ก่อนเริ่มงาน แล้วอ่าน `docs/HANDOFF.md` (ของ Chawanwat) กับ `docs/AI_TESTING.md` ประกอบ

## ผู้ใช้และกฎการทำงาน

- ผู้ใช้คือ **Ken (นภา, GitHub `B1ngzu`)** — Embedded Developer ฝั่ง **Sensor Node + AI** รับผิดชอบ E1 (RTOS), E2 (ISR), E7 (on-device AI) และ AI ปิด loop (M4)
- ตอบ**ภาษาไทย สั้น ตรงประเด็น** ศัพท์เทคนิคใช้อังกฤษ
- **ห้ามอ่าน ส่ง หรือ commit** `.env` และ `*/secrets.h` (มีรหัสผ่านจริง) — ใช้ `secrets.example.h` แทน
- **commit / push เฉพาะเมื่อผู้ใช้สั่ง** และก่อน commit ทำ `docs/CHECKSHEET.md` ข้อ 8 ทุกครั้ง
- วิธีทำงานที่ผู้ใช้ต้องการ:
  - **เขียนโค้ด:** บอก assumption ก่อน, เขียนเท่าที่จำเป็น, แก้เฉพาะจุดตาม style เดิม, ตั้งเกณฑ์ที่ตรวจได้แล้ววนจนผ่าน
  - **ดีบัก:** repro ให้ได้ก่อน → หา fail path → พยายามล้มสมมติฐานก่อนทดสอบ → จดผลทุกรอบแล้วเทียบกัน (อย่าเสนอวิธีแก้ก่อนมี repro)
- ผู้ใช้ต้องอธิบายโค้ดของตัวเองได้ตอน Q&A รายคน — อธิบายเหตุผลเป็นภาษาคนเสมอ

---

## ⚠️ สิ่งที่ต้องรู้ก่อน

1. **งานทั้งหมดในไฟล์นี้อยู่บน branch `node-tinyml`** ไม่ใช่ `main` — `main` เก็บโค้ดเดิมที่ทีมใช้อัดคลิป checkpoint
2. **ไลบรารีโมเดล `MozTrap_inferencing` ไม่ได้อยู่ใน git** ต้องโหลดใหม่จาก Edge Impulse (ดูหัวข้อ Toolchain)
3. **checkpoint (ศ. 20 พ.ย.) เลยมาแล้ว** — ยังไม่รู้ว่าทีมส่งแล้วหรือยัง ถามผู้ใช้ก่อน
4. **ยังไม่มีโค้ด AI ตัวไหนเคยรันบนบอร์ดจริง** — คอมไพล์ผ่านอย่างเดียว

---

## สถานะงาน (5 ขั้นตามแผน TinyML ของทีม)

| ขั้น | งาน | สถานะ |
|---|---|---|
| 1 | FFT baseline | ✅ `tests/fft_test` รันบนบอร์ดแล้ว — **เหลือวัดเสียงพื้นหลังในห้องเงียบ** |
| 2 | เก็บ dataset | 🔶 ใช้ข้อมูลสาธารณะ + Noise ที่อัดด้วยมือถือ — **ยังไม่ได้อัดผ่าน INMP441 และเสียงยุงน้อยเกิน** |
| 3 | เทรน Edge Impulse | 🔶 ได้โมเดล v1.0.6 แล้ว ยังมีจุดอ่อน (ดูด้านล่าง) |
| 4 | ฝังโมเดลลง node | 🔶 `node/node.ino` ตัวใหม่ คอมไพล์ผ่าน — **ยังไม่ได้ทดสอบบนบอร์ด และยังไม่มีพัดลม/เซอร์โว/ฮีตเตอร์** |
| 5 | วัดผลใส่รายงาน | ⬜ ตารางเปล่ารออยู่ใน `docs/AI_TESTING.md` ส่วน D |

---

## ไฟล์ที่ทำบน branch `node-tinyml`

| ไฟล์ | คืออะไร | สถานะ |
|---|---|---|
| `tests/fft_test/fft_test.ino` | FFT 1024 จุด + Hann → `peak_hz`, `mosq_ratio` (พลังงาน 350–800 Hz / ทั้งหมด), DETECT ถ้า ratio > 0.4 และ peak ในช่วงนั้น 3 เฟรมติด | รันบนบอร์ดแล้ว fft ใช้ 6.6 ms |
| `tests/ei_test/ei_test.ino` | อัด 1 วิ → `run_classifier()` → พิมพ์คะแนน + `dsp_ms` / `nn_ms` | คอมไพล์ผ่าน (flash 28%, RAM 18%) |
| `node/node.ino` | firmware โหนดตัวใหม่ (ดูด้านล่าง) | คอมไพล์ผ่าน (flash 76% ของ partition 1.25 MB, RAM 20%) |
| `docs/AI_TESTING.md` | คู่มือทดสอบ A–D ทีละขั้น พร้อมตารางเก็บผล | |

### `node/node.ino` ตัวใหม่

3 FreeRTOS task (E1):

| Task | Core | Priority | หน้าที่ |
|---|---|---|---|
| `audio` | 1 | 4 | I2S → DC blocker → 16-bit (บิตบนของค่า 24 บิต × `GAIN`) → `xStreamBufferSend` · คำนวณ dBFS ทุก 0.5 วิ |
| `inference` | 1 | 2 | รอ slice 8000 samples (0.5 วิ) → `run_classifier_continuous()` (`EI_CLASSIFIER_SLICES_PER_MODEL_WINDOW 2`) → Mosquito > 0.8 สองครั้งติด = detect, cooldown 10 วิ → `xQueueSend(detections)` |
| `comms` | 0 | 1 | รอ queue พร้อม timeout 2 วิ: มี detect → ส่ง `EV_DETECT` ทันที / หมดเวลา → telemetry · `sendWithRetry` (3 × 250 ms), สลับ channel เมื่อหาย 5 ครั้งติด |

- ไม่ได้แก้ `msg.h` หรือ `gateway.ino` เลย — ใช้ `EV_DETECT` + `confidence` ที่มีอยู่ gateway ส่งต่อไป `moztrap/<node>/event` และ dashboard นับ "ยุงที่ตรวจพบ" เอง
- Serial พิมพ์ `audio dropped` ไว้จับกรณี inference ช้ากว่า 0.5 วิ
- ค่าปรับได้ด้านบนไฟล์: `DETECT_THRESHOLD`, `DETECT_IN_A_ROW`, `DETECT_COOLDOWN_MS`, `GAIN`

---

## โมเดล Edge Impulse

- โปรเจกต์ **`B1ngzu / MozTrap`** (id 1167820) บัญชี Edge Impulse ของ Ken — clone มาจาก public project 66054 (Shankar-16, BSD-3 ต้องอ้างอิงในรายงาน)
- Impulse: 16 kHz, window 1000 ms, stride 500 ms, MFE (40 × 99 = 3,960 features) → 1D CNN เล็ก (conv 8 → 16 + dropout 0.25), 100 epochs, lr 0.005
- Deploy: Arduino library, **Quantized (int8) + EON Compiler** — ประมาณการบน ESP32: MFE 422 ms, NN 12 ms, NN RAM 10.6 KB, flash 31 KB
- Labels: `Mosquito`, `Noise`
- ไลบรารีล่าสุด: **v1.0.6** (`ei-moztrap-arduino-1.0.6-...zip`)

### ประวัติการเทรน (ชุด test เดิมทุกรอบ เทียบกันได้)

| รอบ | สิ่งที่เปลี่ยน | Accuracy | Mosquito ถูก | Noise ถูก |
|---|---|---|---|---|
| 1 | ข้อมูลเดิม (~10 นาที) | 94.7% | 89.0% | 100% |
| 2 | + Noise ปรบมือ/พูด/แอร์ (มือถือ) | 93.8% | 86.3% | 97.8% |
| 3 | + Noise ต่อเนื่องเพิ่ม | 91.0% | 78.1% | 97.8% |

v1.0.6 build หลังจากนั้น — ผู้ใช้ทดสอบผ่านมือถือ (Deployment → QR) แล้ว "ค่อนข้างโอเค" กับ เงียบ / ยุง / เสียงอื่น

### จุดอ่อนที่เจอแล้ว

- **ทางลัดของโมเดล:** รอบแรกจำว่า "เสียงดัง = ยุง" (ปรบมือได้ Mosquito 1.00) · รอบต่อมาจำว่า "พลังงานต่อเนื่องช่วง ~300–1000 Hz = ยุง" (ปรบมือรัว ๆ ยังโดน แต่พัดลมไม่โดน)
- **ข้อมูลไม่สมดุล:** Noise ~13 นาที vs Mosquito ~3 นาที → ยิ่งเติม Noise ยิ่งพลาดยุง · ยังไม่ได้ลองติ๊ก **Auto-weight classes**
- **ชุด test มีแค่ 3 ไฟล์ยุง** และความผิดพลาดเกือบทั้งหมดมาจากไฟล์ **M8**
- **ไมค์โน้ตบุ๊ก Acer ตัดเสียงรบกวน** (PurifiedVoice / browser noise suppression) — ห้ามใช้อัด dataset โดยเฉพาะเสียงยุง
- **Safari บน iPhone** อัดคลิปยาวแล้ว fail to upload / หายถ้าสลับแอป — ใช้คลิป ≤ 30 วิ เปิดเสียงจากเครื่องอื่น
- **ลำโพงมือถือ**ดังกว่ายุงจริงและเล่น 400–600 Hz ได้ไม่ดี — ผลทดสอบด้วยลำโพงต้องเขียนข้อจำกัดในรายงาน
- กฎ FFT เป็น threshold ตายตัว **ไม่นับเป็น AI** ตามโจทย์ ใช้เป็น baseline / ตาข่ายกันอีกชั้นได้เท่านั้น

---

## ฮาร์ดแวร์ (ทั้งสองบอร์ดอยู่กับ Ken)

| บอร์ด | MAC | สถานะล่าสุด |
|---|---|---|
| **A — node** | `d8:85:ac:d5:07:5c` | INMP441 ต่อแล้ว · firmware ล่าสุดที่ลงคือ `tests/fft_test` · flash ผ่านช่อง **COM** (`CDCOnBoot=default`) |
| **B — gateway** | `d8:85:ac:d4:ea:30` | Chawanwat flash `gateway.ino` ไว้แล้ว แบบ **`CDCOnBoot=cdc`** → ข้อความ Serial ออก**ช่อง USB** ถ้าเสียบช่อง COM จะเห็นแค่ข้อความบูต · **ยังไม่รู้ว่าตั้ง Wi-Fi ไว้กับฮอตสปอตชื่ออะไร — ถาม Chawanwat** |

- เช็กว่าบอร์ด B ต่อ cloud ได้ไหม: เปิดฮอตสปอตชื่อเดียวกับที่ตั้งไว้ → dashboard ป้าย "เกตเวย์" ต้องเป็นออนไลน์ (ไม่ต้องย้ายสาย)
- **อย่า flash ทับบอร์ด B** ถ้ายังไม่มี `gateway/secrets.h` (ต้องขอ `MQTT_PASSWORD` จาก Chawanwat ทางแชทส่วนตัว)
- `node/secrets.h`: `GATEWAY_MAC` = MAC บอร์ด B, `ESPNOW_CHANNEL` = channel ที่ gateway พิมพ์ตอนบูต
- DS18B20 ใช้บอร์ดโมดูลที่มี pull-up 4.7k แล้ว ต่อ DAT→GPIO7, VCC→**3V3**, GND (โพรบ: เหลือง=DAT, แดง=VCC, ดำ=GND)

---

## Toolchain บน Mac

1. ทำตาม `tools/setup_mac.sh` (arduino-cli + ESP32 core + ไลบรารีของทีม)
2. ลงเพิ่มที่ setup_mac.sh ไม่มี:
   ```bash
   tools/bin/arduino-cli lib install arduinoFFT
   ```
3. **ไลบรารีโมเดล:** Edge Impulse → MozTrap → Deployment → Arduino library → Quantized (int8) → Build → ได้ zip แล้ว
   ```bash
   tools/bin/arduino-cli config set library.enable_unsafe_install true
   tools/bin/arduino-cli lib install --zip-path ~/Downloads/ei-moztrap-arduino-*.zip
   ```
4. FQBN (เลือกตามช่องที่เสียบ):
   - ช่อง COM: `esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,CDCOnBoot=default`
   - ช่อง USB: `esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,CDCOnBoot=cdc`
5. คอมไพล์ครั้งแรกที่มีไลบรารี Edge Impulse ใช้ **10–20 นาที** — รันแบบ background
6. แนะนำตั้ง Partition Scheme เป็น **16M Flash (3MB APP/9.9MB FATFS)** เพราะ `node.ino` ใช้ไป 76% ของ partition เริ่มต้นแล้ว
7. คอมไพล์ `node/` โดยไม่แตะ `secrets.h` จริง: copy โฟลเดอร์ไปที่อื่น แล้วใช้ `secrets.example.h` เป็น `secrets.h` ในสำเนา

---

## บั๊กที่รู้แล้ว (ยังไม่แก้)

- **gateway ทิ้งข้อความทั้งหมดหลัง node รีบูต** — `seq` ของ node อยู่ใน RAM เริ่ม 1 ใหม่ แต่ `isDuplicate()` ใน `gateway.ino` จำ `lastSeq` เดิม (จำลองแล้ว: หลังรีบูต 500 ข้อความ ผ่าน 0) gateway ยังส่ง ACK ให้ node จึงไม่รู้ตัว · แก้ง่าย: ให้ `isDuplicate()` ถือว่า `seq == 1` = node บูตใหม่ → รีเซ็ต · เป็นไฟล์ของ Chawanwat ต้องคุยกันก่อน · ระหว่างนี้: รีเซ็ตบอร์ด B ทุกครั้งที่รีเซ็ตบอร์ด A
- gateway ยังไม่มี store-and-forward (MQTT หลุด → ข้อความหาย) และยังไม่มีคำสั่ง lure กลับไป node
- repo บน GitHub เป็น **private** — ต้องเปิด public หรือเชิญ TA ก่อนส่ง 8 ธ.ค. (M8)

---

## ขั้นต่อไป (เรียงตามลำดับ)

1. **ถามผู้ใช้ว่า checkpoint ส่งแล้วหรือยัง**
2. **ทดสอบบนบอร์ดจริงตาม `docs/AI_TESTING.md`** ส่วน A → B → C · จดค่า `dsp` / `nn` จริง (ประมาณการ 422 ms ตึงกับรอบ 500 ms)
3. **เขียนตัวอัดเสียงผ่านบอร์ด** (บอร์ดส่ง PCM ทาง Serial → Python บันทึก WAV 16 kHz) แล้วอัด dataset ผ่าน INMP441 ในตำแหน่งจริงของเครื่อง
4. **เติมเสียงยุง** ให้ใกล้เคียง Noise (HumBugDB คัดเฉพาะยุงลาย แปลง 16 kHz) · ลอง Auto-weight classes
5. **control task (task ที่ 4)** ตามขาในผังของทีม:
   - พัดลม PWM 25 kHz → GPIO15 · TACH → GPIO16 (pull-up 4.7k, **ISR นับพัลส์ = E2**)
   - เซอร์โว MG996R → GPIO17 · ฮีตเตอร์ IRLZ44N gate → GPIO18 · DS18B20 → GPIO7
   - state machine: ฟัง → เจอยุง → เปิดฝา + พัดลมแรง 10 วิ → ปิดฝา → รอเงียบ 1 วิ → ฟังต่อ (**หยุดฟังตอนพัดลมแรง**)
   - ความปลอดภัย: ฮีตเตอร์ตัดที่ > 40°C, DS18B20 อ่านไม่ได้ = ปิดฮีตเตอร์, timeout เซอร์โว, บูตมาทุกอย่างปิด
6. ประสาน **งาน 2 ของ Chawanwat** (เพิ่ม `peak_hz`, `mosq_ratio`, `bands[8]` ใน `msg.h` ทั้งสองฝั่ง) — ใช้ FFT จาก `tests/fft_test` ได้เลย แต่แก้ `msg.h` ต้อง flash ใหม่ทั้งสองบอร์ด
7. (ทางเลือก) ใช้ FFT เป็นตาข่ายกันอีกชั้นใน node: detect เมื่อโมเดล > 0.8 **และ** พลังงานกองที่ 350–800 Hz

---

## Milestone ที่วางไว้

| ภายใน | งาน |
|---|---|
| 23 พ.ย. | FFT baseline ครบ (รวมวัดห้องเงียบ) |
| 27 พ.ย. | dataset ผ่าน INMP441 ≥ 5 นาที/คลาส |
| 29 พ.ย. | เทรนใหม่ ≥ 90% |
| 3 ธ.ค. | node ครบ: 4 task + ISR + closed loop |
| 6 ธ.ค. | วัดผลครบ (ส่วน D) |
| **8 ธ.ค.** | **Final presentation + demo** |
