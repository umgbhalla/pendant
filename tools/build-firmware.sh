#!/usr/bin/env bash
# Build OpenPendant (RePendant usb_firmware) for open_pendant/nrf5340/cpuapp with OUR keys.
# Never touches a device. Run from anywhere:  tools/build-firmware.sh [build_dir]
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
NCS="${NCS:-$HOME/ncs/v3.4.0}"
SRC="$ROOT/refs/COREkunas__RePendant/usb_firmware"
# RePendant's Opus audit (tools/verify_opus_integration.py) requires the build dir to be
# inside the RePendant checkout, so build there and expose it as build/openpendant.
BUILD="${1:-$SRC/../build/ours}"
mkdir -p "$ROOT/build"; ln -sfn "$BUILD" "$ROOT/build/openpendant"
APP_KEY="$ROOT/dumps/keys/pendant-app-ec256.pem"   # MCUboot (app core) key
NET_KEY="$ROOT/dumps/keys/pendant-net-ec256.pem"   # b0n (net core) key
[ -f "$APP_KEY" ] && [ -f "$NET_KEY" ] || { echo "missing keys in dumps/keys" >&2; exit 1; }
[ -e "$BUILD" ] && { echo "build dir exists ($BUILD); remove it first (RePendant wants a fresh dir)" >&2; exit 1; }
exec nrfutil toolchain-manager launch --ncs-version v3.4.0 --shell -- bash -c "
  set -e
  export ZEPHYR_BASE='$NCS/zephyr'
  cd '$NCS'
  west build -b open_pendant/nrf5340/cpuapp --sysbuild -s '$SRC' -d '$BUILD' -- \
    -DOPENPENDANT_RECORDING_PROFILE=ON -DOPENPENDANT_NATIVE_STORAGE=ON -DOPENPENDANT_LONG_CONTROL=ON \
    -DSB_CONFIG_BOOT_SIGNATURE_KEY_FILE=\\\"$APP_KEY\\\" \
    -DSB_CONFIG_SECURE_BOOT_SIGNING_KEY_FILE=\\\"$NET_KEY\\\"
"
