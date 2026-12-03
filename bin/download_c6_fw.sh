#!/usr/bin/env bash
# Download an ESP32-C6 network adapter firmware into data/ for LittleFS packaging.
#
# Sources:
#   esphome   esphome/esp-hosted-firmware GitHub Pages (default)
#             https://esphome.github.io/esp-hosted-firmware/<tag>/network_adapter_esp32c6.bin
#   arduino   arduino-esp32 hosted co-processor images, i.e. the one the Arduino
#             esp_hosted host of the same version asks for:
#             https://espressif.github.io/arduino-esp32/hosted/esp32c6-v<version>.bin
#
# Usage:
#   bin/download_c6_fw.sh                          # latest esphome release
#   bin/download_c6_fw.sh 2.12.13                  # that version from esphome
#   bin/download_c6_fw.sh 2.12.13 --source arduino # that version from arduino-esp32

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
DATA_DIR="$PROJECT_DIR/data"

TARGET="esp32c6"
SOURCE="pioarduino"
VERSION=""

usage() {
    echo "Usage: $0 [version] [--source arduino|pioarduino]"
    echo "  version   MAJOR.MINOR.PATCH, e.g. 2.12.13 (default: latest esphome release)"
}

while [ $# -gt 0 ]; do
    case "$1" in
        --source)
            SOURCE="${2:-}"
            shift 2
            ;;
        --source=*)
            SOURCE="${1#*=}"
            shift
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            VERSION="$1"
            shift
            ;;
    esac
done

case "$SOURCE" in
    arduino|pioarduino) ;;
    *)
        echo "ERROR: unknown source '$SOURCE' (use arduino or pioarduino)" >&2
        usage >&2
        exit 1
        ;;
esac

if [ "$SOURCE" = "arduino" ] && [ -z "$VERSION" ]; then
    echo "ERROR: --source arduino needs an explicit version (the hosted index has no 'latest')" >&2
    usage >&2
    exit 1
fi

FILENAME="network_adapter_${TARGET}.bin"

if [ "$SOURCE" = "arduino" ]; then
    VERSION="${VERSION#v}"
    DOWNLOAD_URL="https://github.com/espressif/esp-hosted-mcu/tags/download/esp32-${VERSION}/"
    SHA_URL=""
else
    if [ -n "$VERSION" ]; then
        RELEASE_TAG="v${VERSION}"
    else
        echo "Fetching latest pioarduino release tag..."
        RELEASE_TAG=$(curl -fsSL "https://api.github.com/repos/pioarduino/esp-hosted-mcu-firmware/releases/latest" \
            | python3 -c "import sys, json; print(json.load(sys.stdin)['tag_name'])")
    fi
    echo "Release: $RELEASE_TAG"
    DOWNLOAD_URL="https://github.com/pioarduino/esp-hosted-mcu-firmware/releases/download/${RELEASE_TAG}/${FILENAME}"
    SHA_URL="https://github.com/pioarduino/esp-hosted-mcu-firmware/releases/download/${RELEASE_TAG}/SHA256SUMS"
fi

mkdir -p "$DATA_DIR"
OUTPUT="$DATA_DIR/$FILENAME"

echo "Downloading $DOWNLOAD_URL ..."
curl -fL --progress-bar -o "$OUTPUT" "$DOWNLOAD_URL"

# Optional SHA256 verification via a CHECKSUMS or SHA256SUMS file if available.
if [ -n "$SHA_URL" ] && curl -fsSL "$SHA_URL" -o /tmp/esp_hosted_sha256sums 2>/dev/null; then
    EXPECTED=$(grep "$FILENAME" /tmp/esp_hosted_sha256sums | awk '{print $1}' | head -1)
    if [ -n "$EXPECTED" ]; then
        ACTUAL=$(sha256sum "$OUTPUT" | awk '{print $1}')
        if [ "$ACTUAL" = "$EXPECTED" ]; then
            echo "SHA256 verified: $ACTUAL"
        else
            echo "ERROR: SHA256 mismatch!"
            echo "  expected: $EXPECTED"
            echo "  actual:   $ACTUAL"
            rm -f "$OUTPUT"
            exit 1
        fi
    else
        echo "No checksum entry found for $FILENAME — skipping verification."
    fi
else
    echo "(No SHA256SUMS file found — skipping verification.)"
fi

# The image carries its own esp_app_desc version; read it back so a wrong file cannot
# silently end up in the filesystem image.
EMBEDDED=$(python3 - "$OUTPUT" <<'PY'
import re, sys
data = open(sys.argv[1], 'rb').read(4096)
found = re.findall(rb'[ -~]{4,}', data[32:372])
print(found[0].decode() if found else 'unknown')
PY
)
echo "Version inside image: $EMBEDDED"
if [ -n "$VERSION" ] && [ "$EMBEDDED" != "$VERSION" ]; then
    echo "ERROR: image reports $EMBEDDED, expected $VERSION" >&2
    rm -f "$OUTPUT"
    exit 1
fi

echo ""
echo "Saved: $OUTPUT"
echo ""
echo "Next steps:"
echo "  bin/buildfs.sh          # package data/ into LittleFS image"
echo "  bin/upload_fs.sh        # flash the storage partition"
echo "  bin/flash.sh            # flash the app firmware"

