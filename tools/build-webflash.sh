#!/usr/bin/env bash
# Baut beide Firmware-Varianten (ohne / mit Touch) und legt je ein zusammengefügtes
# Image (Bootloader, Partitionen, boot_app0, App ab Offset 0) für den
# Browser-Installer unter docs/firmware/ ab.
set -euo pipefail
cd "$(dirname "$0")/.."
pkg="${PLATFORMIO_CORE_DIR:-$HOME/.platformio}/packages"

build() {  # env  output
  pio run -e "$1"
  local b=".pio/build/$1"
  python3 "$pkg/tool-esptoolpy/esptool.py" --chip esp32s3 merge_bin \
    -o "docs/firmware/$2" \
    --flash_mode keep --flash_freq 80m --flash_size 16MB \
    0x0 "$b/bootloader.bin" \
    0x8000 "$b/partitions.bin" \
    0xe000 "$pkg/framework-arduinoespressif32/tools/partitions/boot_app0.bin" \
    0x10000 "$b/firmware.bin"
}

python3 tools/gen_webpage.py   # Einstellungsseite für die Firmware
python3 tools/gen_demo.py
build t-display-s3 air-traffic-monitor.bin
build t-display-s3-touch air-traffic-monitor-touch.bin
version="$(python3 tools/version.py)"
sed -i.bak -E "s/\"version\": \"[^\"]*\"/\"version\": \"$version\"/" docs/firmware/manifest.json docs/firmware/manifest-touch.json
sed -i.bak -E "s/(<span class=\"ver\">v)[^<]*/\1$version/" docs/index.html
rm docs/firmware/*.bak docs/index.html.bak
python3 tools/make_arduino.py docs/arduino
echo "Version $version"
ls -l docs/firmware/*.bin
