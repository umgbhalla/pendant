# nRF7002 scan-only Wi-Fi driver + RPU firmware patch — hardware verified (2026-12-18)

Device: `/dev/cu.usbmodem1101`, app USB `2FE3:0111` `Pendant Own App`.

## Implementation

- **App-only WLAN board overlay** `build/custom-fw/src/sysbuild/app_wifi.overlay`
  (same pins proven by the earlier `wlanprobe`):
  - QSPI `SCK=P0.17`, `IO0..3=P0.13/14/15/16`, `CSN=P0.18` with DK pull/bias
    and sleep pinctrl;
  - `nrf7002@1` (`nordic,nrf7002-qspi`) at 24 MHz quad mode,
    `iovdd-ctrl-gpios=P0.31`, `bucken-gpios=P0.12`, `host-irq-gpios=P0.23`,
    `iovdd-power-up-delay-ms=1`, required 2.4/5 GHz TX-power ceilings, and
    `wlan0` (`nordic,wlan`); `zephyr,wifi = &wlan0`.
- **Sysbuild/Kconfig scan-only config:**
  - `build/custom-fw/src/sysbuild.conf`:
    `SB_CONFIG_WIFI_NRF70=y`, `SB_CONFIG_WIFI_NRF70_SCAN_ONLY=y`
    (`SB_CONFIG_PARTITION_MANAGER=n`, existing MCUboot single-slot).
  - App config: `CONFIG_WIFI=y`, `CONFIG_WIFI_NRF70=y`,
    `CONFIG_WIFI_USAGE_MODE_SCAN_ONLY=y`, `CONFIG_NRF_WIFI_IF_AUTO_START=y`,
    `CONFIG_NRF_WIFI_LOW_POWER=n`, `CONFIG_NETWORKING=y`,
    `CONFIG_NET_L2_ETHERNET=y`, `CONFIG_NET_NATIVE=n`, `CONFIG_NET_OFFLOAD=y`,
    `CONFIG_NET_L2_WIFI_MGMT=y`, `CONFIG_NET_MGMT=y`,
    `CONFIG_NET_BUF_RX_COUNT=1`, `CONFIG_NET_BUF_TX_COUNT=1`,
    minimal `CONFIG_NET_IPV4=y` (required by Zephyr 4.4 `net_pkt.c`;
    IPv6/TCP/UDP/sockets off), `CONFIG_MAIN_STACK_SIZE=8192`.
  - NCS's `nrf70_fw_ext` path provides the RPU patch from the local SDK tree:
    `~/ncs/v3.4.0/nrfxlib/nrf_wifi/bin/ncs/scan_only/nrf70.bin`
    (`CONFIG_NRF_WIFI_PATCHES_EXTERNAL=y`,
    `CONFIG_NRF_WIFI_PATCHES_EXT_FLASH_DISABLED=y`, RAM load, no external flash
    patch partition). Local SDK blob paths under
    `modules/lib/nrf_wifi/zephyr/blobs/wifi_fw_bins/` were symlinked from the
    already-local `nrfxlib/nrf_wifi/bin/zephyr/` blobs for Zephyr's blob check.
  - Defaults kept: `NRF_WIFI_CTRL_HEAP_SIZE=20000`,
    `NRF_WIFI_DATA_HEAP_SIZE=8000`, `NRF_WIFI_USE_VARIABLE_NET_BUFS=y`.
- **Shell command** `wlanscan` (`build/custom-fw/src/src/wlan.c`):
  - registers `NET_EVENT_WIFI_SCAN_RESULT` / `NET_EVENT_WIFI_SCAN_DONE`;
  - calls `net_mgmt(NET_REQUEST_WIFI_SCAN, net_if_get_default(), ...)` with
    active scan, dwell active 50 ms / passive 130 ms;
  - prints `WLAN_SCAN_RESULT idx=.. ssid=.. chan=.. rssi=.. sec=..` lines
    (hidden SSIDs printed as `<hidden>`) and
    `WLANSCAN_DONE results=.. scan_status=.. scan_done=.. wait_rc=.. rc=..`.
  - `wlanprobe` remains available only when `CONFIG_WIFI_NRF70=n` (the scan
    build replaces it with the driver-owned `wlanscan`).
- **Footprint work:**
  - Initial scan-only build fit at flash 447,252 / 507,738 B (88.09%), RAM
    442,428 / 450,560 B (**98.20%**, only 8,132 B free).
  - Trimmed static buffers by sharing `segment_store_scratch()` between
    `micsegment`/`micsync` and building the `PendantAllMsg` envelope in one
    8 KiB buffer (prefix placed directly before the FlashPage at offset 64),
    removing ~16 KiB of duplicate static buffers:
    - final flash **447,268 / 507,738 B (88.09%, 60,470 B free)**;
    - final RAM **426,108 / 450,560 B (94.57%, 24,452 B free)** (+16,320 B).
  - Delta vs previous no-Wi-Fi app (371,448 B flash / 383,612 B RAM):
    **+75,820 B flash, +42,496 B RAM** for scan-only Wi-Fi (driver + RPU
    scan_only patch + minimal net_if/IPv4/NET_MGMT stack).
- **Final signed app:** **447,419 B** (`0x6d3bb`), sha256
  `325a746638e7bd6efb9193d1239cf3631db42c01e88651ed2eabeefa2f5a798b`,
  CRC32 `0x3a05f291`, imgtool validated (digest
  `3797ec43017c617cb023860f27fb2daf82880deb3878b042421282212b8cb8b0`);
  raw 447,268 B sha256
  `ba0b12d5e4a7adf6ae7159ea4cbab5d22e96370a82d3a81382d0b57b408e5314`.
  Loader unchanged (`fee2b4dc…d010`). Flashed via loader recovery image 0 in
  38.0 s (`build/custom-fw/update-app-wlanscan-opt-2026-12-18.log`).

## Hardware verification (USB shell, final trimmed build)

```text
uart:~$ help
  ...
  wlanscan       : Run nRF7002 scan-only WLAN scan and print result summary

uart:~$ netstatus
net ipc magic=0x4e455431 (NET1) count=28; pcd=0xf103ce5d; extdomain=0x00000012

uart:~$ micsegment list
... seq=1..5 kind=1/2 all crc_ok=1 (5 records preserved)

uart:~$ wlanscan
WLANSCAN_BEGIN request_rc=0
WLAN_SCAN_RESULT idx=1 ssid=Airtel_kush_8093 chan=6 rssi=-40 sec=1
WLAN_SCAN_RESULT idx=2 ssid=Airtel_kush_8093 chan=40 rssi=-49 sec=1
WLAN_SCAN_RESULT idx=3 ssid=<hidden> chan=40 rssi=-50 sec=1
WLAN_SCAN_RESULT idx=4 ssid=<hidden> chan=40 rssi=-50 sec=1
WLAN_SCAN_RESULT idx=5 ssid=<hidden> chan=1 rssi=-73 sec=1
WLAN_SCAN_RESULT idx=6 ssid=Jon Snow_IoT chan=1 rssi=-75 sec=1
WLAN_SCAN_RESULT idx=7 ssid=<hidden> chan=161 rssi=-76 sec=1
WLAN_SCAN_RESULT idx=8 ssid=Jon Snow_5GHz chan=161 rssi=-76 sec=1
WLAN_SCAN_RESULT idx=9 ssid=Jon Snow chan=1 rssi=-76 sec=1
WLAN_SCAN_RESULT idx=10 ssid=Airtel_ajit_3931 chan=6 rssi=-78 sec=1
WLANSCAN_DONE results=10 scan_status=0 scan_done=1 wait_rc=0 rc=0
```

Earlier runs of the same scan-only integration returned 15 and 9 real BSSes
respectively, across 2.4 GHz channels 1/5/6/11/13 and 5 GHz channels 40/161 with
RSSI ranging -26 to -89 dBm; every run ended with `scan_status=0 scan_done=1
wait_rc=0 rc=0`.

After the scan, `micsync 1` still produced its stock `StorageBufferMsg`/`FlashPage`
protobuf (`MICSYNC_PAGE 1 1 809 11`, 17 `MICSYNC_CHUNK` lines,
`MICSYNC_DONE pages=1 packets=11 skipped=0 errors=0 rc=0`), confirming the
shared-buffer RAM trim did not regress stored-page sync. `netstatus` after the
run showed the own net-core heartbeat continuing (`NET1 count=87`).

## What this proves / what remains

- Proves the complete scan-only nRF7002 path on the retail unit: RPU firmware
  patch load over QSPI, `nrf_wifi` driver initialization, `wlan0` offloaded
  interface, and `NET_REQUEST_WIFI_SCAN` returning real 2.4/5 GHz scan results.
- Remaining Wi-Fi work: `NRF70_SYSTEM_MODE`/STA interface + WPA supplicant
  association and local network transport (not enabled here; system-mode
  driver heaps are ~150 KB RAM, so further footprint planning is required),
  plus BLE GATT transport (net-core HCI controller + BLE host stack RAM/flash
  budget).
