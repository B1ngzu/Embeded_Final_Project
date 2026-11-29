# `ai/audio/` — โมเดลตรวจจับเสียงยุง (Edge Impulse)

| ไฟล์ | คืออะไร |
|---|---|
| `ei-moztrap-arduino-1.0.6.zip` | โมเดลที่ใช้อยู่ตอนนี้ — Arduino library ที่ export จาก Edge Impulse (ข้างในมีทั้งตัวทำ MFE และตัวรันโมเดล) |

โปรเจกต์ Edge Impulse: **`B1ngzu / MozTrap`** (id 1167820) — clone มาจาก public project 66054 ของ Shankar-16 (BSD-3, ต้องอ้างอิงในรายงาน)

---

## ลงโมเดลก่อนคอมไพล์ `node/node.ino` หรือ `tests/ei_test`

### 1. Arduino IDE (Windows / Mac)

1. **Sketch → Include Library → Add .ZIP Library...**
2. เลือก `ai/audio/ei-moztrap-arduino-1.0.6.zip` — **ไม่ต้องแตกไฟล์เอง**
3. จะได้ไลบรารีชื่อ `MozTrap_inferencing` ในโฟลเดอร์ Sketchbook (`.../Arduino/libraries/`)

ถ้าเคยลงเวอร์ชันเก่าไว้ ให้ลบโฟลเดอร์ `MozTrap_inferencing` เก่าใน `libraries/` ก่อน แล้วค่อยลงใหม่

### 2. arduino-cli (ทางเลือก)

```bash
arduino-cli config set library.enable_unsafe_install true
arduino-cli lib install --zip-path ai/audio/ei-moztrap-arduino-1.0.6.zip
```

### 3. ไลบรารีอื่นที่ต้องมี

| ไลบรารี | ใช้กับ | ลงยังไง |
|---|---|---|
| `MozTrap_inferencing` | `node`, `tests/ei_test`, `tests/ei_selftest` | zip ในโฟลเดอร์นี้ (ข้อ 1) |
| OneWire, DallasTemperature | `node` (DS18B20) | Library Manager |
| arduinoFFT | `tests/fft_test` เท่านั้น | Library Manager |
| ESP32 core **3.3.x** (Espressif) | ทุกตัว | Boards Manager |

ตั้งค่าบอร์ด: **ESP32S3 Dev Module**, PSRAM **OPI PSRAM**, Flash Size **16MB**, USB CDC On Boot = **Disabled** ถ้าเสียบช่อง COM / **Enabled** ถ้าเสียบช่อง USB

**คอมไพล์ครั้งแรกจะนาน 10–20 นาที** (ไลบรารีมี ~850 ไฟล์) — ไม่ได้ค้าง ครั้งต่อไปจะเร็ว

---

## ⚠️ ต้องมี `build_opt.h` ข้างไฟล์ `.ino` เสมอ

`node/` และ `tests/ei_test/` มีไฟล์ `build_opt.h` บรรทัดเดียว:

```
-DEI_CLASSIFIER_TFLITE_ENABLE_ESP_NN=0
```

ไฟล์นี้**ปิด ESP-NN** (ตัวเร่งความเร็วของ Edge Impulse สำหรับ ESP32-S3) — ถ้าเปิดไว้ บนบอร์ดเรา **โมเดลตอบ Mosquito 1.00 กับทุกอย่าง แม้ความเงียบสนิท** (เจอเมื่อ 25 พ.ย. รายละเอียดใน `docs/OVERNIGHT_REPORT.md`)

ESP32 Arduino core ส่งค่าในไฟล์นี้ให้ทุกไฟล์ที่คอมไพล์ รวมไลบรารีโมเดล — **ไม่ต้องตั้งอะไรเพิ่ม แค่อย่าลบไฟล์นี้** ถ้าสร้าง sketch ใหม่ที่ใช้โมเดล ให้ copy `build_opt.h` ไปด้วย

ปิดแล้วช้าลงเล็กน้อย (nn 4 → 66 ms) แต่ทั้งรอบยังใช้ ~95 ms จากรอบละ 500 ms

**เช็กหลังลงโมเดลใหม่ทุกครั้ง:** รัน `tests/ei_selftest` — ความเงียบต้องได้ mosquito ต่ำ (~0.02) ถ้าได้ ~1.00 แปลว่า ESP-NN ยังเปิดอยู่

---

## ตั้งค่าโมเดลปัจจุบัน (v1.0.6)

| | ค่า |
|---|---|
| Input | เสียง 16 kHz, หน้าต่าง 1000 ms, เลื่อนทีละ 500 ms |
| DSP | MFE: frame 20 ms / stride 10 ms, 40 filters, FFT 256, **low frequency 300 Hz**, noise floor −52 dB |
| Model | 1D CNN (conv 8 → 16 + dropout 0.25), 100 epochs, lr 0.005 |
| Deploy | Quantized (int8) + EON Compiler |
| Labels | `Mosquito`, `Noise` |
| บนบอร์ด | dsp ~28 ms + nn ~66 ms ต่อรอบ (ESP-NN ปิด) |

### ประวัติการเทรน (ชุด test เดิม)

| รอบ | สิ่งที่เปลี่ยน | Accuracy | Mosquito ถูก | Noise ถูก |
|---|---|---|---|---|
| 1 | ข้อมูลเดิมจากโปรเจกต์ที่ clone (~10 นาที) | 94.7% | 89.0% | 100% |
| 2 | + Noise ปรบมือ / พูด / แอร์ (อัดด้วยมือถือ) | 93.8% | 86.3% | 97.8% |
| 3 | + Noise ต่อเนื่อง (ปรบมือรัว พูด เพลง) | 91.0% | 78.1% | 97.8% |

v1.0.6 = build หลังรอบ 3

---

## อัปเดตโมเดลเมื่อเทรนใหม่

1. Edge Impulse → **Deployment** → Arduino library → **Quantized (int8)** + EON → **Build**
2. เอา zip ที่ได้มาวางที่นี่แทนตัวเก่า ตั้งชื่อตามเวอร์ชัน (`ei-moztrap-arduino-<version>.zip`) แล้วลบตัวเก่า
3. แก้ชื่อไฟล์ใน README นี้
4. ลงใน Arduino IDE ใหม่ (ลบโฟลเดอร์เก่าก่อน) → รัน `tests/ei_selftest` เช็ก → แล้วค่อย flash `node`
5. commit zip พร้อมโค้ด เพื่อให้รู้ว่าโค้ดเวอร์ชันไหนใช้คู่กับโมเดลไหน

## เก็บเสียงจากไมค์จริงไปเทรนเพิ่ม

ใช้ `tests/mic_record` + `tools/record_wav.py` อัดเสียงผ่าน INMP441 (ผ่านฟิลเตอร์ 200 Hz แบบเดียวกับที่โมเดลเห็น) ได้ไฟล์ WAV 16 kHz อัปโหลดเข้า Edge Impulse ได้เลย — ⚠️ ตัวอัดเวอร์ชันล่าสุด (ส่งเป็น base64 ที่ 115200) ยังไม่ได้ทดสอบบนบอร์ด
