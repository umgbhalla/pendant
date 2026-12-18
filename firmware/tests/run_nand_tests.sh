#!/usr/bin/env bash
# Host simulated-NAND power-cut harness (no device/hardware access).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
CC="${CC:-cc}"
OUT="${OUT:-$ROOT/build/firmware-tests}"
mkdir -p "$OUT"
"$CC" -std=c11 -Wall -Wextra -Werror \
  -I "$ROOT/firmware/common/storage" \
  "$ROOT/firmware/common/storage/nand_ring.c" \
  "$ROOT/firmware/tests/test_nand_ring.c" \
  -o "$OUT/test_nand_ring"
"$OUT/test_nand_ring"
