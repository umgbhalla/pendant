# BLE GATT transport over net-core HCI controller — hardware verified (2026-12-18)

Device: `/dev/cu.usbmodem1101`, app USB `2FE3:0111` `Pendant Own App`.
Host: macOS Bluetooth (Apple N1), `bleak` in local `.venv`.

## Implementation

### 1. Own net-core HCI controller image (126,244 B, B0N-signed)

- New local build tree `build/custom-ble-net/` Based on NCS
  `zephyr/samples/bluetooth/hci_ipc`, target
  `open_pendant/nrf5340/cpunet` with `EXTRA_DTC_OVERLAY_FILE=net.overlay`:
  - `net.overlay`: B0N `0x0..0x8580`, provision `0x8580..0x8800`, net app
    `s0_partition` `0x8800..0x40000` (`0x37800` bytes), chosen
    `zephyr,code-partition = &s0_partition`, and `&sram0_shared` shrunk from
    `0x10000` to `0xf000` so the last 4 KiB of shared SRAM is reserved for the
    liveness heartbeat outside the OpenAMP vrings.
  - `prj.conf`: `IPC_SERVICE=y`, `MBOX=y`, `BT=y`, `BT_HCI_RAW=y`,
    `BT_MAX_CONN=1`, ACL 251/251, `BT_DATA_LEN_UPDATE=y`,
    `BT_CTLR_DATA_LENGTH_MAX=251`, `BT_CTLR_SDC_TX_PACKET_COUNT=6`,
    `CONFIG_ASSERT=n`, `CONFIG_FW_INFO=y`, `CONFIG_USE_DT_CODE_PARTITION=y`,
    logging/console/printk off.
  - `src/main.c`: NCS HCI IPC sample plus low-priority heartbeat thread
    (`K_THREAD_DEFINE(net_hb, 512, ...)`) writing `NET1` (`0x4e455431`) at
    shared SRAM `0x2007EFF0` and incrementing `0x2007EFF4` every 100 ms.
- Raw controller `build/custom-ble-net/build/zephyr/zephyr.bin`:
  **126,068 B**, CRC32 `0x65b2aab2`, sha256
  `c32917dcd3c2af817692d609c7b813693e1226c7ae730e642f3b531b84334cf9`;
  fw_info at `+0x200` with magic `0x281ee6de,0x8fcebb4c,0x00003502`,
  address/boot_address `0x01008800`, size `0x1ec74`, valid `0x9102ffff`.
- Signed with our net key `build/custom-net/keys/net-ec256.pem` via NCS
  `do_sign.py` + `validation_data.py` (`magic = 0x281ee6de,0x86518483,79106`
  = version 2 / hw 53 / crypto 1 / compat 0):
  - `build/custom-ble-net/signed_by_b0_ble.bin`: **126,244 B**, CRC32
    `0xd2363045`, sha256
    `cf380f231280b978e190bb1674e119062894f192650f8b78171598b9a7800802`;
    validation block magic `dee61e28 83845186 02350100`, address `0x01008800`,
    hash equals SHA256(raw), public key matches our net key, ECDSA signature
    verified with `cryptography`.
  - Offline stock B0N emulator (`build/b0n-harness`, `build/re-venv/bin/python`):
    staged PCD COPY `offset=0x8800`, `len=126,244`:
    `reason=spin_copy_success pc=0x1000660`, `pcd_after=0xf103ce5d` (DONE),
    `flash_matches True`; log `build/custom-ble-net/b0n-verify.log`.

### 2. App-side controller embedding, PCD recovery, and BLE host/GATT

- `build/custom-fw/src/src/net_image.S` embeds
  `build/custom-ble-net/signed_by_b0_ble.bin`; `CMakeLists.txt` adds an
  `OBJECT_DEPENDS` on that binary so changing the controller recompiles
  `net_image.S` (`.incbin` does not emit its own rebuild dependency).
- `build/custom-fw/src/src/net_update.c`: 128 KiB SRAM `net_stage` holds the
  126,244 B controller image; PCD COPY waits up to 20 s; heartbeat addresses
  `0x2007EFF0`/`0x2007EFF4`; post-boot heartbeat wait 2 s; `net_core_init()`
  auto-flashes the embedded controller via stock B0N PCD when `NET1` is absent.
  `build/custom-fw/src/sysbuild/app_ipc.overlay` shrinks app-core
  `sram0_shared` to `0xF000` matching the net-core overlay.
- `build/custom-fw/src/prj.conf` BLE host settings:
  - `CONFIG_BT=y`, `CONFIG_BT_PERIPHERAL=y`, `CONFIG_BT_DEVICE_NAME="Pendant"`,
    `CONFIG_BT_MAX_CONN=1`, `CONFIG_BT_L2CAP_TX_MTU=247`,
    `CONFIG_BT_BUF_ACL_RX_SIZE=251`, `CONFIG_BT_BUF_ACL_TX_SIZE=251`,
    `CONFIG_BT_BUF_ACL_TX_COUNT=2`, `CONFIG_BT_BUF_EVT_RX_COUNT=3`,
    `CONFIG_BT_HCI_IPC_ENDPOINT_BOUND_TIMEOUT_MS=5000`,
    `CONFIG_IPC_SERVICE_BACKEND_RPMSG_SHMEM_RESET=y`.
  - SMP/bonding off for this open GATT transport (`CONFIG_BT_SMP=n`,
    `CONFIG_BT_BONDABLE=n`), BT host crypto PRNG via HCI
    (`CONFIG_BT_HOST_CRYPTO=y`, `CONFIG_BT_HOST_CRYPTO_PRNG=n`).
  - Footprint trims: GATT caching/service-changed/read-multiple, PHY/GAP
    validation, GAP auto-update, dynamic callbacks off; BT RX stack 1024;
    net RX/TX buf pools 2048 each; system workqueue 3072; shell stack 12288;
    generic `device`/`date`/`devmem`/thread shell commands disabled (custom
    shell commands retained; `kernel reboot cold` works).
- `build/custom-fw/src/src/ble.c` implements the stock Limitless GATT UUIDs:
  - service `632de001-604c-446b-a80f-7963e950f3fb` (advertised with name
    `Pendant`);
  - write characteristic `632de002-604c-446b-a80f-7963e950f3fb` (write +
    write-without-response, open permission; echoes each write as a
    notification);
  - notify characteristic `632de003-604c-446b-a80f-7963e950f3fb` + CCC.
  - Fixed locally-administered random static identity
    `F6:CE:36:12:34:56` via `bt_id_create(&addr, NULL)` before `bt_enable`
    (avoids stale host bond state for the factory address; stable across
    reboots).
  - Connection callbacks track MTU/subscription; deferred work restarts
    advertising after disconnect. Shell commands: `blestatus`, `blesend <text>`,
    `bleadv`.
- App final layout (1 MB internal flash):
  - app slot `0x14000..0xDE000` (`0xCA000` = 827,392 B incl. embedded BLE
    controller; region size 827,226 B);
  - audio storage `0xDE000..0xE8000` (`0xA000` = 5 × 8 KiB slots;
    `SEGMENT_SLOT_COUNT=5`);
  - nRF70 RPU patch `0xE8000..0x100000` (`0x18000` = 96 KiB).
  - Reducing audio slots from 18 to 5 was required to fit the embedded
    126 KiB controller + BLE host stack in internal flash.
- Final build footprint:
  - raw app **822,456 B** (`0xC8CB8`), CRC32 `0x748d7865`, sha256
    `019eaae2e1657b54d7d3256eba6d3970b5d4a4b1d790b73b05118b88f815c8cb`;
  - signed app **822,607 B** (`0xC8D4F`), CRC32 `0xcf9f809b`, sha256
    `b385251ba0deee7f8f1abaeebdd69f178c47bd3c0b3bbef06ead3a41257e0ae6`,
    `imgtool verify` OK (digest
    `5909c206c139d9a1374a46586f6c937ee61ecabf7ebafba434fc34ace07ccf42`);
  - linker: **FLASH 822,456 / 827,226 B (99.42%, 4,770 B free)**,
    **RAM 445,296 / 450,560 B (98.83%, 5,264 B free)**.
  - loader unchanged: 53,672 B sha256
    `fee2b4dc0e0da88789f9db8d1aa648c187e7336fe4e8bd3388261b82dd68a010`.
  - Flashed via loader recovery (`build/custom-fw/update-app-ble-gatt-2026-12-18.log`):
    822,607 B, 69.7 s, reset response `{'op': 3, 'group': 0, 'id': 5, 'rc': 0}`.

## Hardware verification

### Boot / net-core controller / heartbeat

After the app upload reset, `net_core_init()` found no `NET1` at
`0x2007EFF0`, flashed the embedded 126,244 B controller through PCD, and B0N
reported DONE. Shell evidence (`build/custom-fw/ble-gatt-boot-check-2026-12-18.log`):

```text
uart:~$ netstatus
net ipc magic=0x4e455431 (NET1) count=16; pcd=0xf103ce5d; extdomain=0x00000012
uart:~$ netstatus
net ipc magic=0x4e455431 (NET1) count=22; pcd=0xf103ce5d; extdomain=0x00000012
uart:~$ blestatus
BLESTATUS addr=F6:CE:36:12:34:56 ready=1 bt_err=0 adv_rc=0 connected=0 mtu=0 subscribed=0 writes=0 last_len=0 last_first=0x00 notifies=0 notify_rc=-1
uart:~$ wlanstatus
WLANSTATUS probe_rc=0 state=0 ssid= chan=0 rssi=0 sec=0 ip=-
```

The incremented `NET1` count proves the new HCI controller image is running
with the shared-SRAM heartbeat, and `bt_err=0 adv_rc=0` proves the BLE host
initialized over HCI IPC and started advertising.

### Host BLE GATT round trip (`bleak`, macOS)

`build/custom-fw/ble-gatt-bleak-test-2026-12-18.log`:

```text
scanning for Pendant...
found 6145FE8C-D5D1-A51B-A2B1-A68ED7961235 Pendant
connected= True
mtu= 247
services= ['632de001-604c-446b-a80f-7963e950f3fb']
NOTIFY 28 b'pendant-ble-gatt-roundtrip-1'
write sent len= 28
ECHO_MATCH= True
NOTIFY 16 b'hello-from-shell'
SHELL blesend: BLESEND len=16 rc=0 notifies=2
SHELL blestatus: BLESTATUS addr=F6:CE:36:12:34:56 ready=1 bt_err=0 adv_rc=0 connected=1 mtu=247 subscribed=1 writes=1 last_len=28 last_first=0x70 notifies=2 notify_rc=0
SHELL_NOTIFY_MATCH= True
total_notes= 2 ['pendant-ble-gatt-roundtrip-1', 'hello-from-shell']
AFTER blestatus: BLESTATUS addr=F6:CE:36:12:34:56 ready=1 bt_err=0 adv_rc=0 connected=0 mtu=0 subscribed=0 writes=1 last_len=28 last_first=0x70 notifies=2 notify_rc=0
TEST_RC 0
```

This verifies: BLE advertising, connection, ATT MTU 247 negotiation, stock
service UUID discovery, host→device GATT write with response, device→host
notification echo, shell-triggered notification, CCC subscription tracking,
and advertising restart after disconnect.

### Reboot persistence and Wi-Fi/audio regression

`build/custom-fw/ble-gatt-reboot-regression-2026-12-18.log` and
`build/custom-fw/ble-gatt-reboot-bleak-2026-12-18.log`:

```text
uart:~$ kernel reboot cold
--- after reboot ---
uart:~$ netstatus
net ipc magic=0x4e455431 (NET1) count=44; pcd=0x00000000; extdomain=0x00000012
uart:~$ blestatus
BLESTATUS addr=F6:CE:36:12:34:56 ready=1 bt_err=0 adv_rc=0 connected=0 mtu=0 subscribed=0 writes=0 last_len=0 last_first=0x00 notifies=0 notify_rc=-1
uart:~$ wlanpatch info
WLANPATCH_INFO off=0xe8000 size=98304 sig=0xdead1eaf images=4 version=0x01020e09 flags=0x1 len=87470 hash=589d3a74 rc=0
uart:~$ wlanstatus
WLANSTATUS probe_rc=0 state=0 ssid= chan=0 rssi=0 sec=0 ip=-
uart:~$ wlanscan
... 12 real BSSes ...
WLANSCAN_DONE results=12 scan_status=0 scan_done=1 wait_rc=0 rc=0
uart:~$ micsegment list
MICSEGMENT_LIST count=0 max_seq=0 slots=5
uart:~$ micsegment 300
MICSEGMENT_STORED seq=1 slot=0 flash_offset=0x0de000 frames=15 packets=16 samples=4800 payload_len=1168 payload_crc=0xdf7ff15a header_crc=0xbf7e358c flash_verify=1 structure_ok=1 cleanup=0 power_off=1 enc_avg_us=13793 rc=0
uart:~$ micsync 1
MICSYNC_BEGIN
MICSYNC_PAGE 1 1 1164 16
MICSYNC_DONE pages=1 packets=16 skipped=0 errors=0 rc=0
```

Host reconnect after reboot (`build/custom-fw/ble-gatt-reboot-bleak-2026-12-18.log`):

```text
found 6145FE8C-D5D1-A51B-A2B1-A68ED7961235 Pendant connected= True mtu= 247
echo= b'after-reboot-echo' match= True
TEST_RC 0
uart:~$ blestatus
BLESTATUS addr=F6:CE:36:12:34:56 ready=1 bt_err=0 adv_rc=0 connected=0 mtu=0 subscribed=0 writes=1 last_len=17 last_first=0x61 notifies=1 notify_rc=0
```

This confirms the BLE GATT transport survives an app-core reboot, coexists with
the nRF7002 system/STA driver and RPU patch, and that the 5-slot audio store
and stock `micsync` path still work.

## Notes / remaining

- **Superseded 2026-12-18:** the write↔notify echo transport described here was
  replaced by the stock `BLEMessageFromNativeToPendant/PendantToNative` envelope
  and `StorageBufferMsg`/`RealTimeAudioData` audio framing documented in
  `docs/evidence/device-ble-proto-audio-2026-12-18.md` (same GATT UUIDs/MTU/
  controller; both paths hardware-verified and reboot-tested). The open GATT
  transport still does not enforce bond/encryption.
- The initial transport was first verified as an open write↔notify transport
  with the stock service/characteristic UUIDs; the stock encrypted
  bond/Pairing remains unimplemented over BLE.
- The generic Zephyr `device`, `date`, `devmem` and thread shell commands were
  disabled to fit the BLE host stack in internal flash; custom shell commands
  and `kernel reboot cold` remain.
- WPA2 association + DHCP + `wlanudp` transport remains blocked on a local
  test AP SSID/passphrase or hotspot from the owner.
