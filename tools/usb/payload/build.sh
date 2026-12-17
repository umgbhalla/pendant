#!/usr/bin/env bash
# Assemble + link RAM payloads (offline; touches no device).
#   spawn_thread.S @ 0x20068200 (thread "ours"),  mailbox.S @ 0x20068500 (thread "rpc")
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p out
nrfutil toolchain-manager launch --ncs-version v3.4.0 --shell -- bash -c '
  set -e
  for spec in spawn_thread:0x20068200:isr_stub mailbox:0x20068500:isr2; do
    n=${spec%%:*}; rest=${spec#*:}; base=${rest%%:*}; ent=${rest#*:}
    arm-zephyr-eabi-as -mcpu=cortex-m33 -mthumb $n.S -o out/$n.o
    arm-zephyr-eabi-ld -Ttext=$base -e $ent out/$n.o -o out/$n.elf
    arm-zephyr-eabi-objcopy -O binary out/$n.elf out/$n.bin
    arm-zephyr-eabi-nm out/$n.elf | grep -E " [tT] " > out/$n.sym
    arm-zephyr-eabi-objdump -d out/$n.elf > out/$n.lst
  done
' 2>&1 | grep -v Warning || true
ls -l out/*.bin; cat out/mailbox.sym
