#!/usr/bin/env python3
# trunk-ignore-all(ruff/F821)
# trunk-ignore-all(flake8/F821): For SConstruct imports
"""Post-build: produce a single combined factory image for serial flashing.

Combines bootloader, partition table, boot_app0 (otadata), the app firmware and
the LittleFS storage image (which carries the ESP32-C6 co-processor firmware)
into one ``firmware.factory-<c6version>.bin``.  All offsets are taken from the
project's ``partitions.csv`` so the image matches the layout the firmware
expects.  Run a normal ``pio run``; the file lands in the build directory.
"""

import re
import sys
from pathlib import Path

Import("env")  # noqa: F821

platform = env.PioPlatform()

sys.path.append(str(platform.get_package_dir("tool-esptoolpy")))
import esptool  # noqa: E402

ESP_IMAGE_MAGIC = 0xE9


def parse_partitions(csv_path):
    """Return {name: (offset_int, size_int)} parsed from a partitions CSV."""
    parts = {}
    for line in Path(csv_path).read_text().splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        tokens = [t.strip() for t in line.split(",")]
        if len(tokens) < 5:
            continue
        name = tokens[0]
        offset = int(tokens[3], 0)
        size = parse_size(tokens[4])
        parts[name] = (offset, size)
    return parts


def parse_size(value):
    value = value.strip()
    if value.startswith(("0x", "0X")):
        return int(value, 16)
    up = value.upper()
    if up.endswith("K"):
        return int(up[:-1]) * 1024
    if up.endswith("M"):
        return int(up[:-1]) * 1024 * 1024
    return int(value)


def read_app_version(image_path):
    """Read the esp_app_desc version string embedded in an ESP image."""
    data = Path(image_path).read_bytes()[:4096]
    if len(data) < 1 or data[0] != ESP_IMAGE_MAGIC:
        return None
    found = re.findall(rb"[ -~]{4,}", data[32:372])
    return found[0].decode() if found else "unknown"


def build_littlefs(data_dir, target_file, fs_size, block_size=4096):
    """Build a LittleFS image from data_dir (mirrors the platform builder)."""
    from littlefs import LittleFS

    block_count = fs_size // block_size
    fs = LittleFS(
        block_size=block_size,
        block_count=block_count,
        read_size=1,
        prog_size=1,
        cache_size=block_size,
        lookahead_size=32,
        block_cycles=500,
        name_max=64,
        disk_version=(2 << 16) | 1,
        mount=False,
    )
    fs.format()
    fs.mount()

    source_path = Path(data_dir)
    if source_path.exists():
        for item in sorted(source_path.rglob("*")):
            if item.name == ".gitkeep":
                continue
            rel = item.relative_to(source_path)
            if item.is_dir():
                fs.makedirs(rel.as_posix(), exist_ok=True)
            else:
                if rel.parent != Path("."):
                    fs.makedirs(rel.parent.as_posix(), exist_ok=True)
                with fs.open(rel.as_posix(), "wb") as dest:
                    dest.write(item.read_bytes())

    Path(target_file).write_bytes(fs.context.buffer)


def make_factory_bin(source, target, env):
    build_dir = Path(env.subst("$BUILD_DIR"))
    parts = parse_partitions(env.subst("$PROJECT_DIR/partitions.csv"))

    c6_image = Path(env.subst("$PROJECT_DATA_DIR")) / "network_adapter_esp32c6.bin"
    version = read_app_version(c6_image) if c6_image.is_file() else "unknown"

    storage_off, storage_size = parts["storage"]
    fs_image = build_dir / "littlefs.bin"
    print(f"[factory] Building LittleFS image ({storage_size} bytes) -> {fs_image}")
    build_littlefs(env.subst("$PROJECT_DATA_DIR"), str(fs_image), storage_size)

    app_off = parts["ota_0"][0]
    otadata_off = parts["otadata"][0]
    bootloader_off = int(env.BoardConfig().get("build.bootloader_addr", "0x2000"), 0)
    parttable_off = 0x8000

    framework_dir = platform.get_package_dir("framework-arduinoespressif32")
    boot_app0 = Path(framework_dir) / "tools" / "partitions" / "boot_app0.bin"

    firmware_bin = Path(env.subst("$BUILD_DIR/${PROGNAME}.bin"))
    bootloader_bin = build_dir / "bootloader.bin"
    partitions_bin = build_dir / "partitions.bin"

    new_file = build_dir / f"firmware.factory-{version}.bin"

    board = env.BoardConfig()
    flash_size = board.get("upload.flash_size", "16MB")
    flash_freq = board.get("build.f_flash", "40m").replace("000000L", "m")
    flash_mode = board.get("build.flash_mode", "dio")
    if flash_mode in ("qio", "qout"):
        flash_mode = "dio"
    memory_type = board.get("build.arduino.memory_type", "qio_qspi")
    if memory_type in ("opi_opi", "opi_qspi"):
        flash_mode = "dout"

    sections = [
        (hex(bootloader_off), str(bootloader_bin)),
        (hex(parttable_off), str(partitions_bin)),
        (hex(otadata_off), str(boot_app0)),
        (hex(app_off), str(firmware_bin)),
        (hex(storage_off), str(fs_image)),
    ]

    cmd = [
        "--chip", env.get("BOARD_MCU"),
        "merge_bin",
        "-o", str(new_file),
        "--flash_mode", flash_mode,
        "--flash_freq", flash_freq,
        "--flash_size", flash_size,
    ]
    print("    Offset   | File")
    for off, path in sections:
        print(f" -  {off:>10} | {path}")
        cmd += [off, path]

    print(f"[factory] -> {new_file.name} (C6 v{version})")
    esptool.main(cmd)


env.AddPostAction("$BUILD_DIR/${PROGNAME}.bin", make_factory_bin)
