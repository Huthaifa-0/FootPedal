#!/bin/sh
# Build the BLE configuration test client with an embedded Info.plist that
# declares Bluetooth usage (macOS kills Bluetooth users that lack one).
# Usage: tools/build_ble_client.sh <output-binary>
set -eu
here=$(cd "$(dirname "$0")" && pwd)
swiftc -O "$here/ble_config_client.swift" -o "$1" \
  -Xlinker -sectcreate -Xlinker __TEXT -Xlinker __info_plist \
  -Xlinker "$here/ble_config_client-Info.plist"
codesign --force --sign - --identifier org.footpedal.ble-config-client "$1"
echo "$1"
