#!/usr/bin/env bash
# Build + run the host behavioral digital-twin simulator (no device access).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
CC="${CC:-cc}"
OUT="${OUT:-$ROOT/build/firmware-tests}"
mkdir -p "$OUT"
COMMON_SRCS=(
  "$ROOT"/firmware/common/state/*.c
  "$ROOT/firmware/common/storage/nand_ring.c"
  "$ROOT/firmware/sim/pendant_sim.c"
)
CFLAGS=(-std=c11 -Wall -Wextra -Werror
  -I "$ROOT/firmware/common/include"
  -I "$ROOT/firmware/common/storage")
"$CC" "${CFLAGS[@]}" "${COMMON_SRCS[@]}" -o "$OUT/pendant_sim"
"$CC" "${CFLAGS[@]}" -DPENDANT_FEATURE_AMBIENT_CAPTURE=1 \
  "${COMMON_SRCS[@]}" -o "$OUT/pendant_sim_ambient"
"$OUT/pendant_sim" all
"$OUT/pendant_sim_ambient" ambient
