#!/usr/bin/env bash
# Assemble + link the RAM payload at 0x20068200 (offline; touches no device).
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p out
nrfutil toolchain-manager launch --ncs-version v3.4.0 --shell -- bash -c '
  set -e
  arm-zephyr-eabi-as -mcpu=cortex-m33 -mthumb spawn_thread.S -o out/spawn_thread.o
  arm-zephyr-eabi-ld -Ttext=0x20068200 -e isr_stub out/spawn_thread.o -o out/spawn_thread.elf
  arm-zephyr-eabi-objcopy -O binary out/spawn_thread.elf out/spawn_thread.bin
  arm-zephyr-eabi-nm out/spawn_thread.elf | grep -E " [tT] " > out/spawn_thread.sym
  arm-zephyr-eabi-objdump -d out/spawn_thread.elf > out/spawn_thread.lst
'
ls -l out/spawn_thread.bin; cat out/spawn_thread.sym
