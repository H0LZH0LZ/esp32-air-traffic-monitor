#!/usr/bin/env bash
# Baut die Firmware und legt ein zusammengefügtes Image (Bootloader, Partitionen,
# boot_app0, App ab Offset 0) für den Browser-Installer unter docs/firmware/ ab.
set -euo pipefail
cd "$(dirname "$0")/.."
pio run -e t-display-s3
b=.pio/build/t-display-s3
pkg="${PLATFORMIO_CORE_DIR:-$HOME/.platformio}/packages"
python3 "$pkg/tool-esptoolpy/esptool.py" --chip esp32s3 merge_bin \
  -o docs/firmware/air-traffic-monitor.bin \
  --flash_mode keep --flash_freq 80m --flash_size 16MB \
  0x0 "$b/bootloader.bin" \
  0x8000 "$b/partitions.bin" \
  0xe000 "$pkg/framework-arduinoespressif32/tools/partitions/boot_app0.bin" \
  0x10000 "$b/firmware.bin"
ls -l docs/firmware/air-traffic-monitor.bin
