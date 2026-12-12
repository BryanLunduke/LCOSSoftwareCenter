#!/bin/sh
# Build lcos-software-center_1.1.0-3_<arch>.deb with dpkg-buildpackage.
set -eu

ROOT="$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

mkdir -p "$ROOT/packaging/debs"
dpkg-buildpackage -us -uc -b
cp "$ROOT"/../lcos-software-center_*.deb "$ROOT/packaging/debs/"
echo "built $(ls "$ROOT"/packaging/debs/lcos-software-center_*.deb)"
