#!/bin/sh
# Run every automated check that needs no FootPedal hardware.
#
#   tools/run_tests.sh [--firmware] [--sanitize]
#
#   (always)    firmware logic tests on this computer (C++11, like the device),
#               Rust tests (shared core, CLI, configurator backend) and the
#               configurator's TypeScript type check; on macOS also the
#               Mac helper's logic tests (Swift)
#   --firmware  also compile both firmware builds (production, diagnostics)
#   --sanitize  run the firmware logic tests under ASan/UBSan as well
#
# Hardware checks (flash + self-tests) are listed in docs/TEST_PLAN.md.
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
firmware=0; sanitize=0
for a in "$@"; do
  case "$a" in
    --firmware) firmware=1 ;;
    --sanitize) sanitize=1 ;;
    -h|--help) sed -n '2,13p' "$0"; exit 0 ;;
    *) echo "unknown option: $a" >&2; exit 2 ;;
  esac
done

step() { printf '\n== %s\n' "$1"; }

step "Firmware logic (host)"
make -s -C "$root/tests/firmware" -B test
if [ "$sanitize" = 1 ]; then
  step "Firmware logic under ASan/UBSan"
  make -s -C "$root/tests/firmware" -B test \
    CXXFLAGS="-std=c++11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -fno-sanitize-recover=all"
fi

step "Rust: shared core (USB only, offline)"
(cd "$root/tools/footpedal-core" && cargo test --offline --quiet)
step "Rust: shared core with Bluetooth"
(cd "$root/tools/footpedal-core" && cargo test --features ble --quiet)
step "Rust: CLI builds"
(cd "$root/tools/footpedal-cli" && cargo build --offline --quiet)
step "Rust: configurator backend"
(cd "$root/app/src-tauri" && cargo test --quiet)
if [ "$(uname)" = Darwin ]; then
  step "Swift: Mac helper logic"
  "$root/tools/build_mac_helper.sh" --test
fi
step "TypeScript: configurator UI"
(cd "$root/app" && npm run --silent build:ui)

if [ "$firmware" = 1 ]; then
  step "Firmware: production build"
  "$root/tools/build_firmware.sh"
  step "Firmware: diagnostics build"
  "$root/tools/build_firmware.sh" --diagnostics
fi
printf '\nAll checks passed.\n'
