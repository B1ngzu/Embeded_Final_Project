# MozTrap: Handoff สำหรับ Claude Code (สถานะ ณ พุธ 18 พ.ย. 2026, 13:10)

> - repo: `~/Documents/01_Uni/EMBED/Embed_finalproject` (ย้ายมาจาก Desktop แล้ว) บน Mac arm64
> - remote: `github.com/B1ngzu/Embeded_Final_Project` branch `main` sync กับ origin แล้ว
> - ผู้ใช้ต้องการคำตอบภาษาไทย สั้น ตรงประเด็น ศัพท์เทคนิคใช้อังกฤษ
> - **ห้าม**อ่าน ส่ง หรือ commit `.env` / `*/secrets.h` (มีรหัสผ่าน) ตอนนี้ ignore อยู่และไม่มีในประวัติ git (เช็กแล้ว 18 พ.ย.)
> - ก่อน commit ให้รันเช็กตาม `docs/CHECKSHEET.md` ข้อ 8 และ commit/push เฉพาะเมื่อผู้ใช้สั่งเท่านั้น
> - เช็กลิสต์การใช้งานบอร์ดทั้งหมดอยู่ใน `docs/CHECKSHEET.md`

## โปรเจกต์
- วิชา Embedded System 2110356 (CEDT จุฬาฯ) final project กลุ่ม "Salmon split" (#51) มีสมาชิก 3 คน
- **MozTrap** เป็นกับดักดูดยุง ใช้ AI ฟังเสียงยุง (INMP441 + TinyML) และล่อยุงด้วย CO₂ จากยีสต์กับความร้อน
- **Checkpoint ศุกร์ 20 พ.ย. 23:59**: วิดีโอไม่เกิน 2 นาที ต้องเห็นข้อมูล**จริง**วิ่งครบ node → gateway → cloud → dashboard (ห้าม mock) ใช้ sensor ตัวเดียวก็พอ
- **Final อังคาร 8 ธ.ค.**: live demo 10 นาที
- ข้อกำหนด:
  - M1: sensor ≥5 ชนิด (บน node ≥2, บน gateway ≥2)
  - M3: node ต้องส่งผ่าน gateway
  - M4: AI closed loop
  - M5: มี storage ที่อ่านย้อนหลังได้ + dashboard
  - M6: แจ้งเตือน
  - M7: safety
  - E1 RTOS, E2 ISR, E4 ack/retry+buffer, E5 TLS + ไม่มี secret ใน repo, E7 on-device AI

## Architecture
- **Node** = บอร์ด A (ESP32-S3, MAC `d8:85:ac:d5:07:5c`) เสียบช่อง **COM** และ flash ด้วย `CDCOnBoot=default`
  - อ่าน INMP441 (I2S) และ DS18B20
  - ส่ง ESP-NOW พร้อม seq/ACK/retry 3×150 ms
  - ถ้า LOST ติดกัน 5 ครั้ง จะไล่หา channel เอง
- **Gateway** = บอร์ด B (MAC `d8:85:ac:d4:ea:30`) เสียบช่อง **USB** และ flash ด้วย `CDCOnBoot=cdc`
  - ต่อ Wi-Fi hotspot 2.4 GHz อยู่ที่ channel 6
  - ส่ง ACK กลับ, ตัด dup, publish JSON ผ่าน MQTT/TLS
  - ทุก 5 วินาที ส่ง `publishEnv()` (BH1750/SCD40/LD2410 OUT)
- **Cloud**: EMQX Serverless
  - host `aa69e414.ala.asia-southeast1.emqxsl.com` (TLS 8883, WSS 8084 path `/mqtt`)
  - CA: `gateway/emqxsl-ca.crt` (DigiCert Global Root G2)
- **Dashboard**: `dashboard/index.html` (mqtt.js@5.10.1 + chart.js@4.4.1) subscribe `moztrap/#`
- **Topics**:
  - `moztrap/<node>/status` {node_id, seq, temp_c, sound_dbfs, event, rx_ms}
  - `moztrap/<node>/event` {detect, confidence}
  - `moztrap/gateway/env` {co2_ppm, temp_c, rh, lux, presence, ms}
  - `moztrap/gateway/online` (retained "1"/"0" ใช้ LWT)
- Struct `Msg` อยู่ใน `node/msg.h` และ `gateway/msg.h` **ต้องเหมือนกันทุกตัวอักษร** ถ้าแก้ฝั่งหนึ่งต้องแก้อีกฝั่ง แล้ว flash ใหม่ทั้งสองบอร์ด

## Pin map
- Node:
  - INMP441: SCK→4, WS→5, SD→6, L/R→GND, VDD→3V3
  - DS18B20: DAT→7 (โมดูลมี pull-up อยู่แล้ว)
  - Fan: PWM→15, TACH→16
  - Servo→17
  - IRLZ44N gate→18
- Gateway:
  - I2C: SDA=15, SCL=16 (BH1750 0x23, SCD40 0x62)
  - LD2410C: UART TX17/RX18 @256000, OUT→8

## Toolchain
- `tools/bin/arduino-cli` + esp32 core 3.3.12, `.venv` (paho-mqtt, pyserial)
- FQBN: `esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,CDCOnBoot=<cdc|default>`
- ถ้าเจอ linker error แปลกๆ ให้เติม `--clean`
- เปิด Serial ค้างไว้จะ upload ไม่ได้

## สถานะปัจจุบัน
- ✅ cloud + dashboard ทดสอบกับ mock (`tools/sim_gateway.py`) แล้ว
- ✅ secrets ทั้งสองฝั่งกรอกครบ (node: `GATEWAY_MAC` = B, `ESPNOW_CHANNEL 6`)
- ✅ flash ทั้งสองบอร์ดแล้ว ไมค์ทดสอบผ่าน (ห้องเงียบ ≈ −40 dBFS, ปรบมือ ≈ −15 dBFS)
- ⚠️ ยังไม่มีการยืนยันว่า end-to-end ด้วยบอร์ดจริงผ่าน (ช่องเช็กใน CHECKSHEET ข้อ 4–6 ยังว่าง)
- ⚠️ DS18B20 ยังไม่ได้ต่อ (ไม่มีไขควงขันขั้วต่อ)
- ⚠️ BH1750 ยังไม่ได้บัดกรีขา
- SCD40 / LD2410C ยังไม่ได้ต่อ ค่าที่ไม่มีจะเป็น `null` และ dashboard แสดง "–"
- แผนคลิป checkpoint: ใช้ INMP441 ตัวเดียว ปรบมือแล้ว dBFS บน dashboard ขยับ แล้วส่งภายในพฤหัส 19

---

## งานใหม่ที่ผู้ใช้ขอ (ทำใน Claude Code)

### งาน 1: ทำ UI dashboard ใหม่ให้สวยขึ้น (`dashboard/index.html`)
คงไว้: ไฟล์เดียว, mqtt.js ผ่าน WSS, ฟอร์ม host/port/user/password (เก็บใน localStorage ยกเว้น password), subscribe `moztrap/#`, การคำนวณ packet loss จาก seq และสถานะ online จาก LWT

สิ่งที่อยากได้:
- **ภาษาไทย** ศัพท์เทคนิคเป็นอังกฤษ ต้องอ่านง่ายทั้ง light และ dark theme และใช้บนมือถือ (~400 px) ได้
- **Header:** ชื่อ MozTrap, pill สถานะ (เชื่อม MQTT / เกตเวย์ออนไลน์), เวลาที่ได้ข้อมูลล่าสุด เมื่อเชื่อมแล้วให้พับฟอร์มเชื่อมต่อเก็บได้
- **การ์ดแบ่งตามบอร์ด:**
  - กลุ่ม "Sensor node (trap-01)": เสียง dBFS, ความถี่เด่น (Hz, จากงาน 2), อุณหภูมิ, seq, packet loss, ยุงที่ตรวจพบ
  - กลุ่ม "Gateway": CO₂, อุณหภูมิห้อง, ความชื้น, lux, มีคน
  - sensor ที่ยังไม่ต่อ (ค่า `null`) ให้แสดง "ยังไม่ต่อ" แบบจางๆ ไม่ใช่ "–" เฉยๆ
- **กราฟ:** ระดับเสียง dBFS แบบ real-time (สำคัญสุด เพราะใช้ในคลิป checkpoint), อุณหภูมิ, **spectrum ของความถี่** จากงาน 2 (bar chart แต่ละ band) และไฮไลต์ช่วงยุง 350–800 Hz
- **Event log** อ่านง่าย แสดงเวลา + topic + ค่าสั้นๆ ไม่ใช่ JSON ดิบยาวๆ
- ทุกอย่างต้องเปลี่ยนแบบ live และเห็นชัดตอนอัดหน้าจอวิดีโอ
- **ห้ามใส่ mock data** ในหน้า dashboard

### งาน 2: ให้ INMP441 อ่าน "ความถี่" (FFT) บน node แล้วส่งขึ้นไปถึง dashboard
เป้าหมาย: เตรียมจับยุงที่กระพือปีก ~350–800 Hz (ยุงลายตัวเมีย ~400–600 Hz) + harmonics และเป็นพื้นฐานของ TinyML ภายหลัง

- **Node (`node/node.ino`):**
  - เก็บ 1024 samples ที่ 16 kHz (หรือ 8 kHz ถ้าอยากได้ resolution ดีขึ้น)
  - ทำ Hann window → FFT ใช้ library `arduinoFFT` (ติดตั้งด้วย `arduino-cli lib install arduinoFFT`) หรือ ESP-DSP
  - คำนวณสิ่งที่จะส่ง:
    - `peak_hz`: ความถี่ที่มีพลังงานสูงสุดในช่วง 100–4000 Hz
    - `mosq_ratio`: พลังงานช่วง 350–800 Hz หารพลังงานรวม 100–4000 Hz (0..1)
    - `bands[8]`: พลังงานแต่ละ band เป็น dB แบบ uint8 หรือ int8 ใช้วาด spectrum บน dashboard (เช่น 100-250, 250-350, 350-500, 500-650, 650-800, 800-1200, 1200-2000, 2000-4000 Hz)
  - ระวัง buffer ใหญ่ อย่าวางบน stack ของ loop ให้ใช้ `static` หรือ PSRAM
  - อย่าให้ loop ส่งข้อมูลช้ากว่าคาบ 2 วินาที
- **Struct `Msg` (ใน `msg.h` ทั้งสองฝั่ง):** เพิ่ม `float peak_hz; float mosq_ratio; int8_t bands[8];`
  - ESP-NOW รับ payload ได้สูงสุด 250 bytes ซึ่งยังเหลือเยอะ
  - ต้องแก้ทั้งสองไฟล์ให้เหมือนกัน แล้ว flash ใหม่**ทั้งสองบอร์ด**
- **Gateway (`gateway/gateway.ino`):** เพิ่มฟิลด์ `peak_hz`, `mosq_ratio`, `bands` (array) ลง JSON ของ `/status` ใช้ NaN → null เหมือนเดิม และเช็กว่า JSON ไม่เกิน buffer (ตอนนี้ char buf[256] และ `setBufferSize(512)`) ถ้าใกล้เต็มให้ขยาย
- **Serial:** พิมพ์ `peak_hz` กับ `mosq_ratio` ต่อท้ายบรรทัดเดิมด้วย
- **ทดสอบ:**
  1. compile ทั้งสองฝั่ง
  2. ทดสอบด้วยการเปิด tone generator บนมือถือ (เช่น 500 Hz แล้วเปลี่ยนเป็น 1500 Hz) → `peak_hz` ต้องตามทัน และ `mosq_ratio` สูงตอน 500 Hz
  3. เปิดเสียงยุงจาก YouTube ใกล้ไมค์ ดูว่า `mosq_ratio` ขึ้น
- อัปเดต `tests/mic_test` ให้พิมพ์ `peak_hz` ด้วยก็ได้ ใช้ debug ได้เร็ว
- อัปเดต `docs/CHECKSHEET.md` ข้อ 5 และ 6 ให้ตรงกับ output ใหม่

### ลำดับที่แนะนำ
1. ยืนยัน end-to-end ด้วยบอร์ดจริงก่อน แล้วอัดคลิป checkpoint ด้วยโค้ดปัจจุบันให้เสร็จ (deadline สำคัญกว่า)
2. งาน 1 (UI) ถ้าเสร็จก่อนอัดคลิปจะได้คลิปสวยขึ้น ทำแค่ฝั่ง web ไม่ต้อง flash บอร์ด
3. งาน 2 (FFT) แก้ทั้ง node, gateway และ msg.h แล้ว flash ใหม่ทั้งคู่ **ทำหลังส่ง checkpoint** หรือทำบน branch แยก

## งานหลัง checkpoint
- TinyML (Edge Impulse; dataset HumBug/Abuzz + เสียงพื้นหลังที่อัดเอง) ใช้ผลจากงาน 2 เป็นฐาน
- closed loop: พัดลมหมุนเบาขณะฟัง → เจอยุงแล้วเร่งดูด
- logger M5 (EMQX Tables หรือ Python → DB/Sheets)
- แจ้งเตือนผ่าน LINE Messaging API
- ส่งคำสั่ง lure จาก gateway กลับไป node
- buffer ใน flash (E4)
- ต่อ DS18B20, บัดกรีและต่อ BH1750, ต่อ SCD40 และ LD2410C ให้ครบ 5 sensor
- อัปเดตเอกสารที่ยังเขียนว่า HiveMQ
