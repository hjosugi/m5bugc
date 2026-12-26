#!/usr/bin/env bash
set -eo pipefail
cd "$(dirname "$0")/.."
patch="$PWD/firmware/CoreS3/bugc.patch"
target="$PWD/.local/cores3"
mkdir -p "$target"
cd "${CORE_ROOT:-../m5cores3}"
# shellcheck disable=SC1091
source tools/env.sh
verify_sources
activate_idf
sdk="$PWD/.local/muse"
git -C "$sdk" apply --check "$patch"
git -C "$sdk" apply "$patch"
trap 'git -C "$sdk" apply --reverse "$patch"' EXIT
ninja -C .local/build-muse -j 3
PYTHONPATH=tools python -c 'from bundle import assemble; assemble()'
cp .local/build-muse/muse-gadget.bin "$target/"
