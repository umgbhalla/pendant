#!/usr/bin/env bash
# Build the tracked clean moment profile and verify the signed image.
# Never touches a device. Keys/net image/board root are local inputs.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SRC="${SRC:-$ROOT/firmware/moment}"
OUT_DIR="${OUT_DIR:-$ROOT/build/moment-fw}"
BUILD="${BUILD:-$OUT_DIR/build}"
case "$OUT_DIR" in /*) ;; *) OUT_DIR="$ROOT/$OUT_DIR" ;; esac
case "$BUILD" in /*) ;; *) BUILD="$ROOT/$BUILD" ;; esac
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

SB_CONF="${SB_CONF:-$OUT_DIR/moment-sysbuild.conf}"
mkdir -p "$OUT_DIR"
sed "s|@PENDANT_APP_KEY@|$APP_KEY|" "$SRC/sysbuild.conf.in" > "$SB_CONF"

SCRATCH_ARGS=()
if [ -n "${PENDANT_NAND_SCRATCH_BLOCK:-}" ]; then
  export PENDANT_NAND_SCRATCH_BLOCK
  SCRATCH_ARGS+=("-DPENDANT_NAND_SCRATCH_BLOCK=$PENDANT_NAND_SCRATCH_BLOCK")
fi
if [ -n "${PENDANT_NAND_SCRATCH_CS:-}" ]; then
  export PENDANT_NAND_SCRATCH_CS
  SCRATCH_ARGS+=("-DPENDANT_NAND_SCRATCH_CS=$PENDANT_NAND_SCRATCH_CS")
fi
if [ -n "${PENDANT_UX_TEST:-}" ]; then
  export PENDANT_UX_TEST
  SCRATCH_ARGS+=("-DPENDANT_UX_TEST=$PENDANT_UX_TEST")
fi
if [ -n "${PENDANT_IMU_TEST:-}" ]; then
  export PENDANT_IMU_TEST
  SCRATCH_ARGS+=("-DPENDANT_IMU_TEST=$PENDANT_IMU_TEST")
fi

west build -b open_pendant/nrf5340/cpuapp --sysbuild -s "$SRC" -d "$BUILD" --pristine=auto -- \
  -DPENDANT_BOARD_ROOT="$BOARD_ROOT" \
  -DPENDANT_NET_IMAGE_BIN="$NET_IMAGE" \
  -DPENDANT_APP_KEY="$APP_KEY" \
  -DSB_CONF_FILE="$SB_CONF" \
  ${SCRATCH_ARGS[@]+"${SCRATCH_ARGS[@]}"}

IMG="$(find "$BUILD" -path '*/zephyr/zephyr.signed.bin' ! -path '*/mcuboot/*' | head -n 1)"
RAW="$(dirname "$IMG")/zephyr.bin"
[ -n "$IMG" ] && [ -f "$IMG" ] || { echo "signed image not found under $BUILD" >&2; exit 1; }
python3 "$HOME/ncs/v3.4.0/bootloader/mcuboot/scripts/imgtool.py" verify \
  --key "$APP_KEY" "$IMG"
ls -l "$IMG" "$RAW"
shasum -a 256 "$IMG" "$RAW"
cp "$IMG" "$OUT_DIR/moment.signed.bin"
cp "$RAW" "$OUT_DIR/moment.bin"
echo "preserved $OUT_DIR/moment.signed.bin"
