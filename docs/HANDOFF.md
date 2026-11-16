# MozTrap: Handoff สำหรับ Claude Code (สถานะ ณ จันทร์ 16 พ.ย. 2026, 11:35)

> repo: `~/Desktop/EMBED/Embed_finalproject` (ใช้ Mac แบบ arm64) ใน repo ต้องมี `git init` แต่ยังไม่มี commit
> ผู้ใช้ต้องการคำตอบภาษาไทย สั้น ตรงประเด็น ศัพท์เทคนิคใช้อังกฤษ
> **ห้าม**อ่าน ส่ง หรือ commit ไฟล์ `.env` / `*/secrets.h` (มีรหัสผ่าน) และต้องเช็ก `git status` ก่อน commit ทุกครั้ง

## โปรเจกต์
- วิชา Embedded System 2110356 (CEDT จุฬาฯ) final project ธีม "Smart Devices" กลุ่ม "Salmon split" (#51) มีสมาชิก 3 คน
- โปรเจกต์ **MozTrap** เป็นกับดักดูดยุงที่ใช้ AI ฟังเสียงยุง (INMP441 + TinyML) ล่อยุงด้วย CO₂ จากยีสต์และความร้อน
- Deadline:
  - **Checkpoint ศุกร์ 20 พ.ย. 23:59**: ส่งวิดีโอไม่เกิน 2 นาที แสดงข้อมูล**จริง** ไหลครบ sensor node → gateway → cloud → dashboard (ห้ามใช้ mock)
  - **Final อังคาร 8 ธ.ค.**: live demo 10 นาที
- ข้อกำหนดหลัก:
  - M1: sensor ≥5 ชนิด (บน node ≥2, บน gateway ≥2)
  - M3: node ส่งผ่าน gateway เท่านั้น
  - M4: AI closed loop
  - M5: เก็บข้อมูลบน cloud ที่อ่านย้อนหลังได้ + มี dashboard
  - M6: แจ้งเตือน
  - M7: safety
- Extra ที่วางแผนไว้: E1 RTOS, E2 ISR, E4 ack/retry+buffer, E5 TLS+credentials (ห้ามมี secret ใน repo), E7 on-device AI

## Architecture
- **Node** (ESP32-S3): อ่าน INMP441 ผ่าน I2S และ DS18B20 แล้วส่ง ESP-NOW ไป gateway โดยใช้ struct `Msg` ใน `msg.h` มี seq + ACK + retry 3×150 ms
- **Gateway** (ESP32-S3): ส่ง ACK กลับ, ตัด duplicate, publish JSON ผ่าน MQTT/TLS และอ่าน BH1750 / SCD40 / LD2410C เอง
- **Cloud**: EMQX Serverless (ฟรี; HiveMQ ตัดแผนฟรีแล้ว)
  - host `aa69e414.ala.asia-southeast1.emqxsl.com`
  - TLS 8883, WSS 8084 path `/mqtt`
  - CA = DigiCert Global Root G2 อยู่ที่ `gateway/emqxsl-ca.crt` (ฝังไว้ใน `gateway/secrets.h` แล้วในชื่อ `MQTT_CA_CERT`)
  - user ใน EMQX: `gateway`, `Clueang`
- **Dashboard**: `dashboard/index.html` ใช้ mqtt.js ผ่าน WSS, subscribe `moztrap/#` ✅ ทดสอบกับ EMQX แล้ว
- **Topics**:
  - `moztrap/<node>/status` {node_id, seq, temp_c, sound_dbfs, event, rx_ms}
  - `moztrap/<node>/event` (detect + confidence)
  - `moztrap/gateway/env` {co2_ppm, temp_c, rh, lux, presence, ms}
  - `moztrap/gateway/online` (retained, LWT)

## Pin map
- Node:
  - INMP441: SCK→GPIO4, WS→GPIO5, SD→GPIO6, L/R→GND, VDD→3V3
  - DS18B20: DAT→GPIO7
  - Fan: PWM→15, TACH→16
  - Servo→17
  - IRLZ44N gate→18
- Gateway:
  - I2C: SDA=15, SCL=16 (BH1750 0x23, SCD40 0x62)
  - LD2410C: UART TX17/RX18 @256000, OUT→GPIO8

## Toolchain
- `tools/bin/arduino-cli` + ESP32 core **3.3.12** + libraries ติดตั้งแล้ว และมี `.venv` (paho-mqtt)
- **FQBN ขึ้นกับช่องที่เสียบบนบอร์ด**:
  - เสียบช่อง **USB** (native, ชื่อพอร์ต `/dev/cu.usbmodem*`): `esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,CDCOnBoot=cdc`
  - เสียบช่อง **COM/UART** (ชื่อพอร์ต `/dev/cu.usbserial-*`): `esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,CDCOnBoot=default` (ถ้าใช้ `cdc` จะไม่เห็น Serial)
- คำสั่งที่ใช้:
  - `arduino-cli board list`
  - `arduino-cli compile --fqbn $FQBN -u -p $PORT <sketch>`
  - `arduino-cli monitor -p $PORT -c baudrate=115200`
- บอร์ดใหม่ที่ยังมีโปรแกรมจากโรงงาน ถ้าเสียบช่อง USB ต้องเข้าโหมด upload เอง: กด BOOT ค้าง → กด RST → ปล่อย BOOT แล้วชื่อพอร์ตจะเปลี่ยน (เช่น `usbmodem1234561` → `usbmodem1101`) upload เสร็จแล้วกด RST

## ไฟล์สำคัญ
- `node/node.ino`: ESP-NOW + retry, อ่าน DS18B20 แบบ non-blocking, อ่าน INMP441 คำนวณ RMS เป็น dBFS (`readSoundDbfs()` ใช้ `ESP_I2S.h`, 16 kHz, 32-bit, ช่อง LEFT)
- `node/msg.h` ต้อง**เหมือนกันทุกตัวอักษร**กับ `gateway/msg.h` (struct มีฟิลด์ `sound_dbfs`)
- `gateway/gateway.ino`: callback ESP-NOW → FreeRTOS queue → ACK/dedup → publish (PubSubClient + WiFiClientSecure + LWT) และมี `publishEnv()` อ่าน BH1750/SCD40/LD2410 OUT ทุก 5 วินาที
- `tests/mic_test/mic_test.ino`: ทดสอบไมค์อย่างเดียว ✅
- `tools/sim_gateway.py`: ตัวส่งข้อมูลจำลอง ใช้ทดสอบเท่านั้น ✅
- `gateway/secrets.h`: สร้างแล้ว มี host, user และ CA ครบ **ผู้ใช้ต้องกรอก `WIFI_SSID`, `WIFI_PASSWORD`, `MQTT_PASSWORD` เอง** (ตอนนี้ยังเป็น CHANGE_ME) Wi-Fi ต้องเป็น 2.4 GHz แนะนำ hotspot มือถือ
- `node/secrets.h`: สร้างแล้ว แต่ `GATEWAY_MAC` / `ESPNOW_CHANNEL` ยังเป็นค่า placeholder
- `.env`: มีไว้ให้ sim_gateway (host + user gateway + รหัส)

## สถานะฮาร์ดแวร์ (บอร์ดมาถึงวันที่ 16 พ.ย.)
- **บอร์ด A = node** (MAC `d8:85:ac:d5:07:5c`): ต่อ INMP441 แล้ว และ flash `tests/mic_test` ผ่านช่อง USB แล้ว ✅
  - ห้องเงียบอ่านได้ ≈ −43…−38 dBFS พูดหรือปรบมือ ≈ −15 dBFS
  - (เสียงพื้นหลังดูสูงกว่าที่ควร ค่อยเช็กตอนทำ FFT)
- **บอร์ด B = gateway**: เสียบช่อง COM/UART แล้ว (`/dev/cu.usbserial-A5069RR4`) **ยังไม่ได้ flash** และยังไม่ได้ต่อ sensor (BH1750 ต่อทีหลังได้ ค่าที่ไม่มีจะเป็น null)

## ขั้นตอนต่อไป
1. ผู้ใช้กรอก `gateway/secrets.h` (Wi-Fi 2.4 GHz + `MQTT_PASSWORD`)
2. flash บอร์ด B: `FQBN=...CDCOnBoot=default`, `PORT=/dev/cu.usbserial-A5069RR4`, `compile -u gateway` แล้วเปิด monitor ต้องเห็น `Gateway MAC .. Wi-Fi channel N` และ `MQTT connecting... ok` และ dashboard ขึ้นสถานะออนไลน์
3. ใส่ MAC ของ gateway เป็น `{0x..,...}` และ channel ลงใน `node/secrets.h`
4. flash `node` ลงบอร์ด A (ช่อง USB, `CDCOnBoot=cdc`) ต้องเห็น `seq N ... sound -40 dBFS ACK` และ dashboard การ์ด "เสียงที่ไมค์" ขยับตามเสียง
5. (ถ้ามีของ) ต่อ BH1750 เข้า gateway และ DS18B20 เข้า node
6. อัดวิดีโอ checkpoint: ให้สองบอร์ดใช้ไฟจากที่ชาร์จแยกกัน วางห่างกัน ปรบมือหรือบังแสงแล้วให้เห็น dashboard เปลี่ยนตาม จากนั้นส่งขึ้น MyCourseVille
7. หลัง checkpoint:
   - FFT หาพลังงานช่วง 350–800 Hz + harmonics แล้วต่อด้วย TinyML (Edge Impulse; dataset HumBug/Abuzz + เสียงพื้นหลังที่อัดเอง)
   - closed loop: พัดลมหมุนเบาขณะฟัง → เจอยุงแล้วเร่งดูด
   - logger M5 (EMQX Tables หรือ Python→DB/Sheets)
   - แจ้งเตือนผ่าน LINE Messaging API (M6)
   - ส่งคำสั่ง lure จาก gateway กลับไป node
   - buffer ใน flash (E4)
   - อัปเดตเอกสารที่ยังเขียนว่า HiveMQ
