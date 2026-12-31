#!/usr/bin/env bash
# HybrisDroid Multi-Device Portability Guard
# Ensures device-specific hardcodes stay strictly inside quirks/ and profiles/.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PATTERN='luigi|RMX3660|RE588BL1|/home/perry|audio\.primary\.holi\.so|android\.hardware\.health-service\.qti'

echo "=== HybrisDroid Portability Check ==="
EXCLUDES=(--exclude-dir=__pycache__ --exclude='*.so' --exclude='*.jar' --exclude='*.apk')
if [ "${1:-}" != "--strict" ]; then
    EXCLUDES+=(--exclude='build*.sh')
fi

HITS="$(grep -rnE "${EXCLUDES[@]}" \
    --binary-files=without-match \
    "$PATTERN" \
    "$ROOT/bridges" "$ROOT/container" "$ROOT/hwc-wayland" "$ROOT/settings" 2>/dev/null \
    | grep -vE ':\s*(#|//|\*)' || true)"

if [ -n "$HITS" ]; then
    echo "FAIL: device-specific hardcode(s) found outside quirks/ and profiles/:"
    echo "$HITS"
    exit 1
fi
echo "PASS: 0 device-specific hardcodes in shared runtime code."
