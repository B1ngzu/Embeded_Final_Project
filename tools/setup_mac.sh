#!/usr/bin/env bash
# One-time setup on macOS: arduino-cli + ESP32 core + libraries + Python venv.
# Run from Terminal:  bash tools/setup_mac.sh
set -euo pipefail
cd "$(dirname "$0")/.."
ROOT="$PWD"; BIN="$ROOT/tools/bin"; mkdir -p "$BIN"
ESP32_URL="https://espressif.github.io/arduino-esp32/package_esp32_index.json"

echo "==> arduino-cli"
if command -v arduino-cli >/dev/null 2>&1; then ACLI="$(command -v arduino-cli)"
else
  [ -x "$BIN/arduino-cli" ] || curl -fsSL https://raw.githubusercontent.com/arduino/arduino-cli/master/install.sh | BINDIR="$BIN" sh
  ACLI="$BIN/arduino-cli"
fi
"$ACLI" version

echo "==> ESP32 board package (Espressif) — this download is large, give it a few minutes"
"$ACLI" core update-index --additional-urls "$ESP32_URL"
"$ACLI" core install esp32:esp32 --additional-urls "$ESP32_URL"

echo "==> Arduino libraries"
for lib in "OneWire" "DallasTemperature" "SparkFun SCD4x Arduino Library" "BH1750" "ld2410" "ESP32Servo" "PubSubClient" "ArduinoJson"; do
  "$ACLI" lib install "$lib"
done

echo "==> Python venv + packages"
python3 -m venv "$ROOT/.venv"
"$ROOT/.venv/bin/pip" install --upgrade pip >/dev/null
"$ROOT/.venv/bin/pip" install -r "$ROOT/requirements.txt"

echo "==> Test compile (node + gateway)"
FQBN="esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,CDCOnBoot=cdc"
"$ACLI" compile --fqbn "$FQBN" "$ROOT/node"
"$ACLI" compile --fqbn "$FQBN" "$ROOT/gateway"

echo
echo "Done. Next:"
echo "  1) cp node/secrets.example.h node/secrets.h ; cp gateway/secrets.example.h gateway/secrets.h"
echo "  2) Plug in a board, find its port:  ls /dev/cu.*"
echo "  3) Upload:  $ACLI upload -p /dev/cu.usbmodemXXXX --fqbn $FQBN gateway"
echo "  4) Serial:  $ACLI monitor -p /dev/cu.usbmodemXXXX -c baudrate=115200"
