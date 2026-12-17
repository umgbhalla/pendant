# nRF7002 minimal app-side WLAN bus initialization — hardware verified (2026-12-18)

Device: `/dev/cu.usbmodem1101`, app USB `2FE3:0111` `Pendant Own App`.

## Pinout / board evidence

- The vendored factory 1.1.0 full-Wi-Fi app payload contains the string
  `nrf7002dk_nrf5340_cpuapp`, indicating the stock Wi-Fi build used Nordic's
  nRF7002 DK board configuration.
- NCS `nrf7002dk/nrf5340/cpuapp` DTS (`nrf5340_cpuapp_common_pinctrl.dtsi`,
  `nrf70_common.dtsi`) defines:
  - QSPI `SCK=P0.17`, `IO0..3=P0.13/14/15/16`, `CSN=P0.18`
  - `BUCKEN=P0.12`, `IOVDD_CTRL=P0.31`, `HOST_IRQ=P0.23`
- Those exact pins were configured in the app-only overlay
  `build/custom-fw/src/sysbuild/app_wifi.overlay`; hardware register reads below
  confirm they are correct on this retail unit.

## Implementation

- **App-only WLAN overlay** `build/custom-fw/src/sysbuild/app_wifi.overlay`:
  - adds `qspi_default`/`qspi_sleep` pinctrl for the five QSPI + CSN pins with
    the DK pull/bias settings;
  - enables `&qspi` and defines `nrf7002@1` (`nordic,nrf7002-qspi`) at 24 MHz
    quad mode with `iovdd-ctrl-gpios=<P0.31>`, `bucken-gpios=<P0.12>`,
    `host-irq-gpios=<P0.23>`, `iovdd-power-up-delay-ms=<1>`, required 2G/5G
    TX-power properties, and a `wlan0` (`nordic,wlan`) child; `zephyr,wifi =
    &wlan0`.
- **Kconfig:** `CONFIG_NRF70_BUSLIB=y`,
  `CONFIG_NRF70_ON_QSPI=y` (selected by DT), `CONFIG_NRFX_QSPI=y`; full
  `CONFIG_WIFI`/`CONFIG_WIFI_NRF70` and `CONFIG_NETWORKING` remain **disabled**
  (no RPU firmware patch load, no WPA supplicant/LwIP stack yet).
- **Shell command** `wlanprobe` (`build/custom-fw/src/src/wlan.c`):
  1. `rpu_init()` — configure BUCKEN/IOVDD outputs and power sequence;
  2. `qspi_dev()->init(qspi_defconfig())` — QSPI pins, 24 MHz quad mode, NRFX QSPI;
  3. `rpu_enable()` — wake RPU at 8 MHz, enable RPU clocks, restore QSPI clock;
  4. read `RDSR0` (opcode 0x05), `RDSR1` (0x1f), `RDSR2` (0x2f) and six sysbus
     identity/register words (0x714, 0x71c, 0x720, 0x728, 0x734, 0x738) and
     compare to NCS nRF7002 bus-test expected values;
  5. `rpu_disable()` + `dev->deinit()` power the RPU off and deinit QSPI.
- **Final signed app:** **371,598 B** (`0x5ab8e`), sha256
  `d204c9fa4606fff5b24deb2714e57ec04acffa39d566693a6a4e49e68412ac98`,
  CRC32 `0x964b4351`, imgtool validated (digest
  `8ae46420c4d0ae93d6095d9c495254601ad7f50ff6ce8b96e9a112b0a43a82a7`);
  raw 371,448 B sha256
  `2466e6718a1a97542195cc864d44ed184f0b3137011b8466e1fcd6eb47af3f22`;
  flash 371,448 / 507,738 B (73.16%), RAM 383,612 / 450,560 B (85.14%).
  Loader unchanged (`fee2b4dc…d010`). Flashed via loader recovery image 0 in
  31.5 s (`build/custom-fw/update-app-wlanprobe-2026-12-18.log`).

## Hardware verification (USB shell)

```text
uart:~$ help
  ...
  wlanprobe      : Initialize nRF7002 power/QSPI/RPU minimally, read ID/sysbus
                   registers, power off

uart:~$ netstatus
net ipc magic=0x4e455431 (NET1) count=20; pcd=0x00000000; extdomain=0x00000012

uart:~$ micsegment list
... seq=1..5 kind=1/2 all crc_ok=1 (5 records preserved)

uart:~$ wlanprobe
WLANPROBE init=0 qspi=0 enable=0 rdsr0=0x42(rc=0) rdsr1=0x02(rc=0) rdsr2=0x01(rc=0)
WLAN_SYSBUS addr=0x714 val=0x000003f3 expect=0x000003f3 match=1 rc=0
WLAN_SYSBUS addr=0x71c val=0x0110f13f expect=0x0110f13f match=1 rc=0
WLAN_SYSBUS addr=0x720 val=0x000003f3 expect=0x000003f3 match=1 rc=0
WLAN_SYSBUS addr=0x728 val=0x0003073f expect=0x0003073f match=1 rc=0
WLAN_SYSBUS addr=0x734 val=0x0003073f expect=0x0003073f match=1 rc=0
WLAN_SYSBUS addr=0x738 val=0x03013f8f expect=0x03013f8f match=1 rc=0
WLANPROBE_DONE match=1 cleanup_off=0 qspi_deinit=0 powered_off=1
```

Running `wlanprobe` a second time produced identical readings and again ended
with `match=1 cleanup_off=0 qspi_deinit=0 powered_off=1`. `netstatus`
afterwards showed the own net-core `NET1` heartbeat continuing (`count=38`,
`extdomain=0x12`), and stored audio segments remained intact.

## What this proves / what remains

- Proves the nRF7002 is present, its power-enable and QSPI pinout is correct,
  24 MHz quad-QSPI communication works, the RPU wakes and clocks run, and its
  status/sysbus registers return the expected nRF7002 defaults. This resolves
  the previous low-confidence pinout and "dormant/unbound" hardware concern for
  the physical Wi-Fi chip.
- Still **unimplemented**: loading the nRF70 RPU firmware patch and bringing up
  the full `nrf_wifi` driver / network interface / scan or WPA association, and
  any local-network or cloud transport. Full Wi-Fi stack footprint will need a
  dedicated build plan: default RPU patch is ~87 KB, driver control/data heaps
  are ~28 KB (scan-only) or ~150 KB (system mode), while the app currently has
  ~136 KB flash and ~67 KB RAM headroom.
- Still **unimplemented**: BLE GATT transport. The reference HCI controller
  net-core image is ~126 KB, which fits the existing 192 KB PCD staging buffer,
  but adding the BLE host stack to this app and the net-core controller image
  together exceed current app flash/RAM budgets without feature trimming or
  moving the net-image source out of the app slot.
