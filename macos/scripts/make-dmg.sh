#!/usr/bin/env bash
# Build SpareCam-macos-<version>.dmg from an existing SpareCam.app.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
VERSION="${1:-0.1.0}"
APP="${2:-/Applications/SpareCam.app}"
OUT_DIR="${ROOT}/macos/build/release"
DMG_NAME="SpareCam-macos-${VERSION}.dmg"
STAGING="$(mktemp -d /tmp/sparecam-dmg.XXXXXX)"
cleanup() { rm -rf "$STAGING"; }
trap cleanup EXIT

if [[ ! -d "$APP" ]]; then
  echo "Missing app bundle: $APP" >&2
  exit 1
fi

mkdir -p "$OUT_DIR" "$STAGING"
ditto "$APP" "$STAGING/SpareCam.app"
ln -s /Applications "$STAGING/Applications"
rm -f "$OUT_DIR/$DMG_NAME"
hdiutil create \
  -volname "SpareCam" \
  -srcfolder "$STAGING" \
  -ov \
  -format UDZO \
  -imagekey zlib-level=9 \
  "$OUT_DIR/$DMG_NAME"
echo "$OUT_DIR/$DMG_NAME"
