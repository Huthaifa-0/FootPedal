#!/bin/sh
# Build the FootPedal desktop app if needed, then open it (macOS).
#
#   tools/run_app.sh            build only when the code changed, then open
#   tools/run_app.sh --rebuild  always build first
#
# The first run takes several minutes; later runs open the app straight away.
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
app="$root/app/src-tauri/target/release/bundle/macos/FootPedal.app"

missing=""
command -v npm >/dev/null 2>&1 || missing="$missing Node (https://nodejs.org)"
command -v cargo >/dev/null 2>&1 || missing="$missing Rust (https://rustup.rs)"
xcode-select -p >/dev/null 2>&1 || missing="$missing Xcode-command-line-tools (run: xcode-select --install)"
if [ -n "$missing" ]; then
  echo "Install these first, then reopen Terminal:$missing" >&2
  exit 1
fi

need_build=0
[ "${1:-}" = "--rebuild" ] && need_build=1
[ -d "$app" ] || need_build=1
if [ "$need_build" = 0 ]; then
  # Rebuild if any app source is newer than the built app.
  newer=$(find "$root/app/ts" "$root/app/ui" "$root/app/src-tauri/src" \
    "$root/app/src-tauri/tauri.conf.json" "$root/app/src-tauri/tauri.macos.conf.json" \
    "$root/app/src-tauri/Cargo.toml" "$root/mac-helper" \
    "$root/tools/footpedal-core/src" -newer "$app" -type f \
    ! -path "*/ui/js/*" 2>/dev/null | head -1)
  [ -n "$newer" ] && need_build=1
fi

if [ "$need_build" = 1 ]; then
  cd "$root/app"
  [ -d node_modules ] || { echo "Installing the app's tools (once)..."; npm ci; }
  echo "Building the app (the first time takes several minutes)..."
  npm run tauri build -- --bundles app
fi

echo "Opening $app"
open "$app"
