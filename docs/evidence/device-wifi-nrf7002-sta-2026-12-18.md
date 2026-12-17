# nRF7002 full system/STA driver + WPA2 supplicant + internal-flash RPU patch — implemented; system-mode scan/patch hardware verified (2026-12-18)

Device: `/dev/cu.usbmodem1101`, app USB `2FE3:0111` `Pendant Own App`.

## Implementation

- **RPU patch moved out of the app image into an internal-flash partition.**
  The system-mode `default/nrf70.bin` patch is **87,522 B** (sha256
  `36b84d10037a9609a2a0fe86a0ef5b53fcd5fc2e88621c6d8f0f711b76775b1e`,
  CRC32 `0x18a75d64`), too large to embed alongside the existing audio/crypto
  app in the original 507,738 B app region.
  - `build/custom-fw/src/sysbuild/app_storage.overlay` now defines:
    - `slot0_partition`: `0x014000..0x0C4000` (`0xB0000` = 720,896 B max;
      loader still accepts images up to `0xEC000` from `0x14000`);
    - `pendant_storage`: `0x0C4000..0x0E8000` (`0x24000` = 144 KiB = 18 ×
      8 KiB OPNDOP1 slots, preserving slot 0 at `0xC4000` for new captures);
    - `nrf70_wifi_fw_partition`/`nrf70_fw_partition`: `0x0E8000..0x100000`
      (`0x18000` = 96 KiB internal-flash RPU patch area).
  - `SEGMENT_SLOT_COUNT` updated to 18 in `segment_store.h`/`.c`.
  - `build/custom-fw/src/sysbuild.conf`:
    `SB_CONFIG_WIFI_NRF70=y`, `SB_CONFIG_WIFI_NRF70_SYSTEM_MODE=y`,
    `SB_CONFIG_WIFI_PATCHES_EXT_FLASH_STORE=y`.
    App config receives `CONFIG_NRF_WIFI_PATCHES_EXT_FLASH_STORE=y`,
    `CONFIG_NRF_WIFI_PATCHES_BUILTIN=n`, `CONFIG_NRF_WIFI_FW_FLASH_CHUNK_SIZE=4096`
    (patch read from flash in 4 KiB chunks by `nrf70_fw_ext` with SHA-256
    integrity check).
  - Local NCS build fix: `~/ncs/v3.4.0/nrf/sysbuild/Kconfig.mcuboot`
    `MCUBOOT_WIFI_PATCHES_HAS_UPDATE_SLOT` now additionally requires
    `!MCUBOOT_MODE_SINGLE_APP`; otherwise NCS forces
    `MCUBOOT_MIN_UPDATEABLE_IMAGES=2` while single-app mode caps the value at 1,
    even though this app does not use MCUboot patch DFU. Loader rebuilt byte-identical:
    `53,672 B`, sha256 `fee2b4dc…d010`.
  - `build/custom-fw/upload_wlan_patch.py` (host, local-only; never commits the
    vendor binary) uploads the NCS `nrfxlib/nrf_wifi/bin/ncs/default/nrf70.bin`
    over the USB shell using `wlanpatch` in 64-byte (128-hex-char) chunks, padded
    with two `0xFF` bytes to a 4-byte multiple for nRF NVMC word writes, and
    verifies on-device CRC32 + header.
- **Full system/STA app config (`build/custom-fw/src/prj.conf`):**
  - `CONFIG_WIFI_USAGE_MODE_STA=y` (replaces scan-only), WPA2-Personal
    supplicant via NCS external PSA crypto (`CONFIG_WIFI_NM_WPA_SUPPLICANT=y`,
    `WIFI_NM_WPA_SUPPLICANT_CRYPTO_EXT=y`, `HOSTAP_CRYPTO_ALT_PSA=y`);
    WPA3/SAE disabled (`WIFI_NM_WPA_SUPPLICANT_WPA3_IMPLEMENTATION_NONE=y`,
    `HOSTAP_CRYPTO_WPA3_PSA=n`), legacy crypto/WEP disabled, supplicant debug
    strings disabled (`WIFI_NM_WPA_SUPPLICANT_NO_DEBUG=y`). Disabling WPA3 and
    debug saved ~20.3 KiB and ~24.0 KiB flash respectively vs initial
    system-mode build.
  - Native IPv4 stack with UDP + DHCPv4 + sockets: `CONFIG_NET_NATIVE=y`,
    `CONFIG_NET_IPV4=y`, `CONFIG_NET_UDP=y`, `CONFIG_NET_TCP=n`,
    `CONFIG_NET_DHCPV4=y`, `CONFIG_NET_SOCKETS=y`,
    `CONFIG_NET_MAX_CONTEXTS=4`, `CONFIG_NET_BUF_RX_COUNT=4`,
    `CONFIG_NET_BUF_TX_COUNT=4`, `CONFIG_NET_IF_UNICAST_IPV4_ADDR_COUNT=1`,
    `CONFIG_NET_CONTEXT_SYNC_RECV=y`.
  - Driver/supplicant RAM trimmed:
    `CONFIG_NRF_WIFI_CTRL_HEAP_SIZE=20000`,
    `CONFIG_NRF_WIFI_DATA_HEAP_SIZE=30000`,
    `CONFIG_NRF70_RX_NUM_BUFS=8`, `CONFIG_NRF70_MAX_TX_TOKENS=5`,
    `CONFIG_HEAP_MEM_POOL_SIZE=32000` (includes supplicant mandatory 30 KiB),
    `CONFIG_HEAP_MEM_POOL_IGNORE_MIN=y`; `net_update.c` staging reserve trimmed
    from 192 KiB to 128 KiB (still covers our own 21,020 B net image and the
    reference BLE controller image if needed).
- **New shell commands (`build/custom-fw/src/src/wlan.c`):**
  - `wlanpatch info | erase | write <off> <hex> | crc <len>` — inspect, erase,
    write word-aligned chunks, and compute CRC32 over the `nrf70_fw_partition`
    internal-flash area.
  - `wlansta <ssid> [wpa2-passphrase]` — `NET_REQUEST_WIFI_CONNECT` with
    `WIFI_SECURITY_TYPE_PSK` or `WIFI_SECURITY_TYPE_NONE` (band unknown, channel
    any), waits for `NET_EVENT_WIFI_CONNECT_RESULT`, starts
    `net_dhcpv4_start(iface)`, waits for `NET_EVENT_IPV4_DHCP_BOUND`, prints
    `WLANSTA_CONNECT_BEGIN/RESULT`, `WLANSTA_DHCP`, `WLANSTA_DONE`.
  - `wlanstatus` — `NET_REQUEST_WIFI_IFACE_STATUS` + IPv4 address.
  - `wlanudp <ipv4> <port> <payload>` — UDP socket via `zsock_*`, `sendto`,
    3 s `zsock_poll`, `recvfrom`, prints `WLANUDP dst=... sent=... poll_rc=...
    recv=... reply=... rc=...`.
  - Existing `wlanscan` kept; it now runs on the system-mode driver.

## Build footprint

- Final raw app: **683,640 B** (`0xA6E78`), CRC32 `0x2d9fbe2e`, sha256
  `0c8a38edb5137764b87c1e0489a715ff6bde9b81ed577684a5f381e08014e48e`.
- Final signed app: **683,791 B** (`0xA6F0F`), CRC32 `0xda090003`, sha256
  `235ae5ed21506db6fb49895b87434d5da1b6629d9c39ff4bc67ca6daca252343`;
  `imgtool verify` OK (digest
  `646d53a0c2f126733c98972b6caa82248ec05ab2f82ef97ba66ef25707623bf7`).
- Linker output: **FLASH 683,640 / 720,730 B (94.85%, 37,090 B free)**;
  **RAM 444,940 / 450,560 B (98.75%, 5,620 B free)**.
  Signed app occupies `0x14000..0xBAF0F`, leaving 37,105 B before the audio
  partition at `0xC4000`.
- Loader unchanged: 53,672 B, sha256
  `fee2b4dc0e0da88789f9db8d1aa648c187e7336fe4e8bd3388261b82dd68a010`.
- Flashing log `build/custom-fw/update-app-wlan-sta-2026-12-18.log`: uploaded
  683,791 B via loader recovery image 0 in 57.8 s, reset response
  `{'op': 3, 'group': 0, 'id': 5, 'rc': 0}`, app booted as `2FE3:0111`.

## Hardware verification

### 1. Patch partition upload, CRC, and persistence across reboot

Before upload, app booted and shell worked; `wlanpatch info` showed the new
`0xE8000` partition contains stale bytes from the old layout, then erase set it
to `0xFFFFFFFF`:

```text
uart:~$ wlanpatch info
WLANPATCH_INFO off=0xe8000 size=98304 sig=0x72726120 ... rc=0
uart:~$ wlanpatch erase
WLANPATCH_ERASE off=0xe8000 size=98304 rc=0
uart:~$ wlanpatch info
WLANPATCH_INFO off=0xe8000 size=98304 sig=0xffffffff ... rc=0
```

`build/custom-fw/upload_wlan_patch.py` wrote all 1,368 chunks (64 bytes each,
last padded to 4 bytes) and verified on-device:

```text
patch=/Users/zeus/ncs/v3.4.0/nrfxlib/nrf_wifi/bin/ncs/default/nrf70.bin raw=87522 padded=87524 chunk=64 raw_crc=0x18a75d64
  0x155e4/0x155e4 100.0% 98.2s
wlanpatch crc 87522
WLANPATCH_CRC len=87522 crc=0x18a75d64
wlanpatch info
WLANPATCH_INFO off=0xe8000 size=98304 sig=0xdead1eaf images=4 version=0x01020e09 flags=0x1 len=87470 hash=589d3a74 rc=0
WLANPATCH_UPLOAD_OK
```

After `kernel reboot cold`, `wlanpatch info` still reported the same header
(`sig=0xdead1eaf images=4 version=0x01020e09 flags=0x1 len=87470
hash=589d3a74`, `rc=0`), proving the patch persists in internal flash.
Log: `build/custom-fw/upload-wlan-patch-2026-12-18.log`.

### 2. System-mode RPU firmware loaded from internal-flash partition

After reboot the system-mode driver loaded the patch from `0xE8000` and
performed a live scan (first run of `wlanscan` on full system firmware):

```text
uart:~$ netstatus
net ipc magic=0x4e455431 (NET1) count=143; pcd=0x00000000; extdomain=0x00000012
uart:~$ wlanpatch info
WLANPATCH_INFO off=0xe8000 size=98304 sig=0xdead1eaf images=4 version=0x01020e09 flags=0x1 len=87470 hash=589d3a74 rc=0
uart:~$ wlanscan
WLANSCAN_BEGIN request_rc=0
WLAN_SCAN_RESULT idx=1 ssid=<hidden> chan=6 rssi=-27 sec=1
WLAN_SCAN_RESULT idx=2 ssid=<hidden> chan=6 rssi=-27 sec=1
WLAN_SCAN_RESULT idx=3 ssid=Airtel_kush_8093 chan=6 rssi=-40 sec=1
WLAN_SCAN_RESULT idx=4 ssid=<hidden> chan=40 rssi=-50 sec=1
WLAN_SCAN_RESULT idx=5 ssid=<hidden> chan=40 rssi=-50 sec=1
WLAN_SCAN_RESULT idx=6 ssid=Airtel_kush_8093 chan=40 rssi=-50 sec=1
WLAN_SCAN_RESULT idx=7 ssid=Jon Snow chan=1 rssi=-75 sec=1
WLAN_SCAN_RESULT idx=8 ssid=Airtel_ajit_3931 chan=6 rssi=-75 sec=1
WLAN_SCAN_RESULT idx=9 ssid=Jon Snow_5GHz chan=161 rssi=-76 sec=1
WLAN_SCAN_RESULT idx=10 ssid=<hidden> chan=161 rssi=-77 sec=1
WLAN_SCAN_RESULT idx=11 ssid=Rakesh2.4G chan=11 rssi=-81 sec=4
WLAN_SCAN_RESULT idx=12 ssid=<hidden> chan=13 rssi=-85 sec=1
WLANSCAN_DONE results=12 scan_status=0 scan_done=1 wait_rc=0 rc=0
uart:~$ wlanstatus
WLANSTATUS probe_rc=0 state=0 ssid= chan=0 rssi=0 sec=0 ip=-
uart:~$ wlansta
usage: wlansta <ssid> [wpa2-passphrase]
```

Log: `build/custom-fw/wlan-sta-boot-check-2026-12-18.log`.

### 3. Audio storage/sync regression on the new 18-slot layout

```text
uart:~$ micsegment list
MICSEGMENT_LIST count=0 max_seq=0 slots=18
uart:~$ micsegment 300
MICSEGMENT_STORED seq=1 slot=0 flash_offset=0x0c4000 frames=15 packets=16 samples=4800 payload_len=1168 payload_crc=0x8ee9cf7a header_crc=0xf6956d42 flash_verify=1 structure_ok=1 cleanup=0 power_off=1 enc_avg_us=13793 rc=0
uart:~$ micsegment list
MICSEGMENT_ENTRY slot=0 seq=1 kind=1 frames=15 packets=16 samples=4800 payload_len=1168 payload_crc=0x8ee9cf7a header_crc=0xf6956d42 created_ms=33328 flash_offset=0x0c4000 crc_ok=1
MICSEGMENT_LIST count=1 max_seq=1 slots=18
uart:~$ micsegment read 1
MICSEGMENT_READ seq=1 slot=0 kind=1 flash_offset=0x0c4000 frames=15 packets=16 samples=4800 payload_len=1168 payload_crc=0x8ee9cf7a header_crc=0xf6956d42 flash_crc_ok=1 structure_ok=1 created_ms=33328
uart:~$ micsync 1
MICSYNC_BEGIN
MICSYNC_PAGE 1 1 1166 16
... 16 chunks ...
MICSYNC_DONE pages=1 packets=16 skipped=0 errors=0 rc=0
uart:~$ netstatus
net ipc magic=0x4e455431 (NET1) count=334; pcd=0x00000000; extdomain=0x00000012
```

Log: `build/custom-fw/wlan-sta-regression-2026-12-18.log`. Note: the new
partition layout overwrote the previous seq1–5 records (they lived at the old
`0x90000` storage start, now inside the app slot); the new capture/store/sync
path is verified on the relocated 18-slot partition.

## Remaining blocker for STA association/local transport

WPA2 association + DHCP + `wlanudp` transport could **not** be executed on
hardware yet because this session has no AP credentials or local test AP/hotspot
(the host has no passwordless local AP setup and the visible BSSes are secured).
Needed from the owner: SSID + passphrase of a local test AP/hotspot (or enable a
temporary hotspot on the laptop/phone). Then run:

```text
uart:~$ wlansta <ssid> <passphrase>
uart:~$ wlanstatus
uart:~$ wlanudp <host_ip> <udp_port> <payload>
```

against a host UDP echo responder bound on the same LAN to verify WPA2
association, DHCP-bound IPv4 address, and bidirectional local transport.
BLE GATT transport remains after that (still needs net-core BLE controller
image and host stack budget).
