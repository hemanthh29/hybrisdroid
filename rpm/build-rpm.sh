#!/usr/bin/env bash
# Build HybrisDroid RPMs from rpm/hybrisdroid.spec using rpmbuild or Sailfish mb2.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
VER="$(awk '/^Version:/{print $2}' "$ROOT/rpm/hybrisdroid.spec")"
NAME="hybrisdroid-${VER}"
TOPDIR="${RPM_TOPDIR:-/tmp/hybrisdroid-rpmbuild}"

if command -v mb2 >/dev/null 2>&1; then
    echo "build-rpm.sh: building via Sailfish Platform SDK (mb2)..."
    exec mb2 -s "$ROOT/rpm/hybrisdroid.spec" build
fi

if ! command -v rpmbuild >/dev/null 2>&1; then
    echo "build-rpm.sh: neither mb2 nor rpmbuild found." >&2
    echo "Run this script inside the Sailfish Platform SDK (or install rpmbuild)." >&2
    exit 1
fi

rm -rf "$TOPDIR"
mkdir -p "$TOPDIR"/{BUILD,RPMS,SOURCES,SPECS,SRPMS}
cp "$ROOT/rpm/hybrisdroid.spec" "$TOPDIR/SPECS/"
git -C "$ROOT" archive --format=tar.gz --prefix="${NAME}/" HEAD -o "$TOPDIR/SOURCES/${NAME}.tar.gz"
rpmbuild --define "_topdir $TOPDIR" -ba "$TOPDIR/SPECS/hybrisdroid.spec"
ls -lh "$TOPDIR/RPMS/"*/*.rpm
