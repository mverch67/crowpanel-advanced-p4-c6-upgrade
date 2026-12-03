# Crowpanel Advanced — ESP32-P4 C6 SDIO OTA

Upgrades the ESP32-C6 co-processor firmware on a CrowPanel ESP32-P4 board
using SDIO OTA via `esp_hosted`.

## Quick Start

```bash
# Optional but recommended: verify local toolchain first
bin/check-env.sh

# Option 1: auto-detect target
# First run: reads MAC, asks which display model (5"/7"/9"/10.1"), stores answer in .board-target-map
# Subsequent runs: recognises the MAC automatically — no prompt needed
bin/upgrade-c6.sh --auto

# Option 2: specify target explicitly
bin/upgrade-c6.sh crowpanel-p4-50
# or
bin/upgrade-c6.sh crowpanel-p4-70-90-101
```

## Manual installation steps

```bash
# Pick one target name:
#   crowpanel-p4-50
#   crowpanel-p4-70-90-101
TARGET=crowpanel-p4-50

# 1. Download the latest C6 firmware into data/
bin/download_c6_fw.sh

# 2. Build the app firmware (also produces firmware.factory-<ver>.bin)
bin/build.sh "$TARGET"

# 3a. Flash individual partitions (development workflow)
bin/buildfs.sh "$TARGET"
bin/upload_fs.sh "$TARGET"
bin/flash.sh "$TARGET"

# 3b. OR flash the combined factory image (simplest, recommended for end users)
esptool --chip esp32p4 --port /dev/ttyUSB0 --baud 921600 \
    write-flash 0x0 .pio/build/$TARGET/firmware.factory-*.bin
```

The factory image combines bootloader, partition table, otadata, app firmware,
and LittleFS storage (containing the C6 payload) into a single binary flashed
at offset `0x0`. It is produced automatically by `merge_factory.py` as a
post-build step.

## Project Layout

```
bin/
  check-env.sh        verify Python + PlatformIO + esptool, with install guidance
  upgrade-c6.sh       one-shot download + build + uploadfs + flash
  detect_target.sh    optional target auto-detection helper
  download_c6_fw.sh   auto-download latest C6 firmware into data/
  mklittlefs.sh       compatibility wrapper around buildfs.sh
  buildfs.sh          package data/ → LittleFS image
  upload_fs.sh        flash LittleFS storage partition
  build.sh            build app firmware (also produces factory image)
  flash.sh            flash app firmware
boards/
  crowpanel-p4.json   elecrow advanced p4 board definition
data/
  network_adapter_esp32c6.bin   C6 payload (download_c6_fw.sh or manual)
partitions.csv        custom partition table (ota_0/ota_1/storage/slave_fw)
platformio.ini        PlatformIO config
fix_p4_linker.py      pre-build script: linker patch + Kconfig patch
merge_factory.py      post-build script: combined factory image for serial flash
src/
  main.cpp            P4 host app (OTA phases + esp_hosted init)
  ota_littlefs.c/h    LittleFS OTA implementation
```

## Partition Table

| Name      | Type | SubType  | Offset     | Size   |
|-----------|------|----------|------------|--------|
| nvs       | data | nvs      | 0x9000     | 16K    |
| otadata   | data | ota      | 0xd000     | 8K     |
| phy_init  | data | phy      | 0xf000     | 4K     |
| ota_0     | app  | ota_0    | 0x10000    | 2M     |
| ota_1     | app  | ota_1    | 0x210000   | 2M     |
| storage   | data | littlefs | 0x410000   | 1920K  |
| slave_fw  | data | 0x40     | 0x5f0000   | 2M     |

## ESP32-C6 Co-Processor Firmware

Downloaded from [esphome/esp-hosted-firmware](https://github.com/esphome/esp-hosted-firmware/releases) GitHub Pages.
`bin/download_c6_fw.sh` automatically picks the latest release tag via the GitHub API.

To download manually (replace version as needed):

```bash
curl -L -o data/network_adapter_esp32c6.bin \
    https://esphome.github.io/esp-hosted-firmware/v2.12.13/network_adapter_esp32c6.bin
```

## Build Requirements (Linux)

- [PlatformIO (pioarduino fork)](https://platformio.org/) (VS Code extension or [CLI](https://github.com/pioarduino/pioarduino-core-installer))
- Platform: `pioarduino` 55.03.312-1
- Framework: Arduino + ESP-IDF (mixed)
- Python 3 (for `fix_p4_linker.py` pre-build script)
