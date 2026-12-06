#!/bin/sh
# Build (and optionally upload) the FootPedal firmware from a clean checkout.
#
#   tools/build_firmware.sh [--diagnostics] [--upload <port>] [--out <dir>]
#
#   --diagnostics   development build: serial diagnostics + self-test commands
#                   (needed by tools/*_selftest.py). Never ship this.
#   --upload PORT   flash the board after building, e.g. /dev/cu.usbmodem1101
#   --out DIR       where build output goes (default: build/firmware[-diag])
#
# The Seeed nRF52 core cannot build a sketch whose path contains spaces, so the
# sketch is copied to a temporary folder without spaces first.
# arduino-cli is found via $ARDUINO_CLI, then PATH, then the Arduino IDE 2 app.
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
fqbn="Seeeduino:nrf52:xiaonRF52840"
diag=0; port=""; out=""
while [ $# -gt 0 ]; do
  case "$1" in
    --diagnostics) diag=1 ;;
    --upload) port="$2"; shift ;;
    --out) out="$2"; shift ;;
    -h|--help) sed -n '2,13p' "$0"; exit 0 ;;
    *) echo "unknown option: $1" >&2; exit 2 ;;
  esac
  shift
done
[ -n "$out" ] || { out="$root/build/firmware"; [ "$diag" = 1 ] && out="$out-diag"; }

cli="${ARDUINO_CLI:-}"
[ -n "$cli" ] || cli=$(command -v arduino-cli 2>/dev/null || true)
ide="/Applications/Arduino IDE.app/Contents/Resources/app/lib/backend/resources/arduino-cli"
[ -n "$cli" ] || { [ -x "$ide" ] && cli="$ide"; }
[ -n "$cli" ] || { echo "arduino-cli not found: install it or Arduino IDE 2, or set ARDUINO_CLI" >&2; exit 1; }

tmp=$(mktemp -d "${TMPDIR:-/tmp}/footpedal-build.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
cp -R "$root/firmware/FootPedal" "$tmp/FootPedal"
mkdir -p "$out"

set -- compile --fqbn "$fqbn" --warnings all --build-path "$out" \
  --build-property "compiler.cpp.extra_flags=-DFOOTPEDAL_DIAGNOSTICS=$diag"
[ -n "$port" ] && set -- "$@" --upload --port "$port"
"$cli" "$@" "$tmp/FootPedal"
echo "Firmware ($([ "$diag" = 1 ] && echo diagnostics || echo production) build): $out/FootPedal.ino.zip"
