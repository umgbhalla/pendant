#!/usr/bin/env bash
# Host mock test for bounded single-block raw NAND driver (no device access).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
CC="${CC:-cc}"
OUT="${OUT:-$ROOT/build/firmware-tests}"
mkdir -p "$OUT"
"$CC" -std=c11 -Wall -Wextra -Werror \
  -I "$ROOT/firmware/common/storage" \
  "$ROOT/firmware/common/storage/nand_bounded.c" \
  "$ROOT/firmware/tests/test_nand_bounded.c" \
  -o "$OUT/test_nand_bounded"
"$OUT/test_nand_bounded"
