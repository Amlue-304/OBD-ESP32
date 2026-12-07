#!/bin/bash
# Flash the already-built application without erasing Wi-Fi, bonds or preferences.
set -euo pipefail
PROJECT_ROOT="$(cd "$(dirname "$0")/../../.." && pwd)"
cd "$PROJECT_ROOT"
export IDF_TOOLS_PATH="$PROJECT_ROOT/build/espressif-tools"
APP_IMAGE="$PROJECT_ROOT/build/releases/pending/mini_gauge.bin"
MANIFEST="$PROJECT_ROOT/build/releases/pending/manifest.json"
SERIAL_PORT="${1:?Usage: flash_current.sh /dev/cu.your-device}"
PYTHON="${IDF_PYTHON_ENV_PATH:-$IDF_TOOLS_PATH/python_env/idf5.5_py3.9_env}/bin/python"
if [ ! -x "$PYTHON" ]; then
    PYTHON="python3"
fi
if [ ! -f "$APP_IMAGE" ]; then
    echo "No built firmware found: $APP_IMAGE" >&2
    exit 1
fi
"$PYTHON" - "$APP_IMAGE" "$MANIFEST" <<'PY'
import hashlib,json,sys
from pathlib import Path
image,manifest=map(Path,sys.argv[1:])
data=json.loads(manifest.read_text())
if hashlib.sha256(image.read_bytes()).hexdigest()!=data['firmware_sha256']:
    raise SystemExit('Firmware hash differs from the pending manifest; build again.')
PY
"$PYTHON" "$PROJECT_ROOT/tools/firmware_baseline.py" --manifest "$MANIFEST"
"$PYTHON" -m esptool --chip esp32s3 --port "$SERIAL_PORT" -b 460800 \
    --before default_reset --after hard_reset write_flash \
    --flash_mode dio --flash_size 32MB --flash_freq 80m 0x10000 "$APP_IMAGE"
