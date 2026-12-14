#!/bin/sh
# Build the FootPedal Helper for macOS (adds the pedal's held Shift, Control,
# Option and Command to keys from any keyboard; see mac-helper/).
#
#   tools/build_mac_helper.sh --test      compile and run the logic tests
#   tools/build_mac_helper.sh <out-dir>   build <out-dir>/FootPedal Helper.app
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
src="$root/mac-helper"
[ $# -eq 1 ] || { sed -n '2,7p' "$0"; exit 2; }

if [ "$1" = "--test" ]; then
  tmp=$(mktemp -d)
  trap 'rm -rf "$tmp"' EXIT
  swiftc -O "$src/Sources/ModifierCore.swift" "$src"/Tests/*.swift -o "$tmp/helper-tests"
  "$tmp/helper-tests"
  exit 0
fi

out=$1
app="$out/FootPedal Helper.app"
rm -rf "$app"
mkdir -p "$app/Contents/MacOS"
cp "$src/Info.plist" "$app/Contents/Info.plist"
swiftc -O -target "$(uname -m)-apple-macos13.0" "$src"/Sources/*.swift \
  -o "$app/Contents/MacOS/FootPedalHelper"
codesign --force --sign - --identifier org.footpedal.helper "$app"
echo "Built $app"
