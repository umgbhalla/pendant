#!/usr/bin/env bash
# Build the tracked clean moment profile and verify the signed image.
# Never touches a device. Keys/net image/board root are local inputs.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SRC="${SRC:-$ROOT/firmware/moment}"
BUILD="${BUILD:-$ROOT/build/moment-fw/build}"
APP_KEY="${PENDANT_APP_KEY:-$ROOT/build/custom-fw/keys/custom-app-ec256.pem}"
NET_IMAGE="${PENDANT_NET_IMAGE_BIN:-$ROOT/build/custom-ble-net/signed_by_b0_ble.bin}"
BOARD_ROOT="${PENDANT_BOARD_ROOT:-$ROOT/refs/COREkunas__RePendant/independent_firmware}"
TOOLBIN="${NCS_TOOLBIN:-/opt/nordic/ncs/toolchains/ccc010f809/bin}"
export PATH="$TOOLBIN:$PATH"
export ZEPHYR_BASE="${ZEPHYR_BASE:-$HOME/ncs/v3.4.0/zephyr}"
export ZEPHYR_TOOLCHAIN_VARIANT="${ZEPHYR_TOOLCHAIN_VARIANT:-zephyr}"
export ZEPHYR_SDK_INSTALL_DIR="${ZEPHYR_SDK_INSTALL_DIR:-/opt/nordic/ncs/toolchains/ccc010f809/opt/zephyr-sdk}"

[ -f "$APP_KEY" ] || { echo "missing app signing key: $APP_KEY" >&2; exit 1; }
[ -f "$NET_IMAGE" ] || { echo "missing net-core image: $NET_IMAGE" >&2; exit 1; }
[ -d "$BOARD_ROOT" ] || { echo "missing board root: $BOARD_ROOT" >&2; exit 1; }

SB_CONF="$ROOT/build/moment-fw/moment-sysbuild.conf"
mkdir -p "$ROOT/build/moment-fw"
sed "s|@PENDANT_APP_KEY@|$APP_KEY|" "$SRC/sysbuild.conf.in" > "$SB_CONF"

west build -b open_pendant/nrf5340/cpuapp --sysbuild -s "$SRC" -d "$BUILD" --pristine=auto -- \
  -DPENDANT_BOARD_ROOT="$BOARD_ROOT" \
  -DPENDANT_NET_IMAGE_BIN="$NET_IMAGE" \
  -DPENDANT_APP_KEY="$APP_KEY" \
  -DSB_CONF_FILE="$SB_CONF"

IMG="$(find "$BUILD" -path '*/zephyr/zephyr.signed.bin' ! -path '*/mcuboot/*' | head -n 1)"
RAW="$(dirname "$IMG")/zephyr.bin"
[ -n "$IMG" ] && [ -f "$IMG" ] || { echo "signed image not found under $BUILD" >&2; exit 1; }
python3 "$HOME/ncs/v3.4.0/bootloader/mcuboot/scripts/imgtool.py" verify \
  --key "$APP_KEY" "$IMG"
ls -l "$IMG" "$RAW"
shasum -a 256 "$IMG" "$RAW"
cp "$IMG" "$ROOT/build/moment-fw/moment.signed.bin"
cp "$RAW" "$ROOT/build/moment-fw/moment.bin"
echo "preserved $ROOT/build/moment-fw/moment.signed.bin"
