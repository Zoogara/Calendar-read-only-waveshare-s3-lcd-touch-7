#!/bin/bash
# Makes a development build (the only kind that accepts plain-http updates) and sends it to the display over Wi-Fi.
# Asks for the config page password; it is not stored. The display must already be running a development build.
#   tools/ota.sh [display-address]
cd "$(dirname "$0")/.." || exit 1
[ -n "$IDF_PATH" ] && command -v idf.py >/dev/null || source "$HOME/esp/esp-idf/export.sh" >/dev/null || exit 1
tools/dev_build.sh build || exit 1
read -r -s -p "Config page password: " pass
echo
GCAL_PASS="$pass" python3 tools/gcal_remote.py ota --device "${1:-192.168.0.119}" --build build-dev/gcal_display.bin
