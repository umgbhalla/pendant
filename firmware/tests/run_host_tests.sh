#!/usr/bin/env bash
# Host check for hardware-agnostic state machines. No device/hardware access.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
CC="${CC:-cc}"
OUT="${OUT:-$ROOT/build/firmware-tests}"
mkdir -p "$OUT"
CFLAGS=(-std=c11 -Wall -Wextra -Werror -I "$ROOT/firmware/common/include")
"$CC" "${CFLAGS[@]}" \
  "$ROOT/firmware/tests/test_state_machines.c" \
  "$ROOT"/firmware/common/state/*.c \
  -o "$OUT/test_state_machines_default"
"$OUT/test_state_machines_default"
"$CC" "${CFLAGS[@]}" -DPENDANT_FEATURE_AMBIENT_CAPTURE=1 \
  "$ROOT/firmware/tests/test_state_machines.c" \
  "$ROOT"/firmware/common/state/*.c \
  -o "$OUT/test_state_machines_ambient"
"$OUT/test_state_machines_ambient"
