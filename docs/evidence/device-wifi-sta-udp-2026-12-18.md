# nRF7002 STA WPA2 association + DHCP + local UDP transport — hardware verified (2026-12-18)

Device: `/dev/cu.usbmodem1101`, app USB `2FE3:0111` `Pendant Own App`.
Host: macOS `en0` at `192.168.1.15`.
Test AP: owner-provided `Airtel_kush_8093` (WPA2-Personal PSK; passphrase not
stored in this repo or in the logs).

This closes the last unimplemented part of **win state 3**: local audio
pipeline + nRF7002 Wi-Fi STA/WPA association + local transport + BLE GATT
transport (including stock audio protobufs over BLE).

## Implementation change: `wlansta` status polling

`build/custom-fw/src/src/wlan.c` previously waited on
`NET_EVENT_WIFI_CONNECT_RESULT` / `NET_EVENT_IPV4_DHCP_BOUND` semaphores. On
NCS hostap/system-mode, association and DHCP completed in the driver/supplicant
but the app callback did not receive the connect-result event, so `wlansta`
reported `wait_rc=-11 done=0` after 25 s even though `wlanstatus` showed
`state=9` (`WIFI_STATE_COMPLETED`) and an IP address.

`cmd_wlansta` now:

1. issues `NET_REQUEST_WIFI_CONNECT` with the same WPA2 PSK parameters;
2. calls `(void)net_dhcpv4_start(iface)` immediately;
3. polls `NET_REQUEST_WIFI_IFACE_STATUS` + `net_if_ipv4_get_global_addr(...,
   NET_ADDR_PREFERRED)` every 200 ms (up to 25 s) until `status.state ==
   WIFI_STATE_COMPLETED` and a preferred IPv4 address is present;
4. reports the actual state/IP in `WLANSTA_CONNECT_RESULT`, `WLANSTA_DHCP`, and
   `WLANSTA_DONE`.

Credentials are not persisted; after reboot the STA returns to `state=0
ssid= ip=-` until `wlansta` is run again.

## Build and upload

- Raw app: **824,436 B** (`0xC9474`), CRC32 `0x69395116`, sha256
  `c5fe16a5ecd8999596e4d59f93e493bb4d9689e2411b71f8c79cdc86876ef981`.
- Signed app: **824,588 B** (`0xC950C`), CRC32 `0xbdb1c870`, sha256
  `2624530432e1880a116140152e67b4156e043f831f4a0050dfe86fd11fdc617a`;
  `imgtool verify` passes (digest
  `b81f5a5c5fa3ca98304e364a28745a3d08894f25bd9f93387ecdf8c2f6aa1105`).
- Linker footprint: **FLASH 824,436 / 827,226 B (99.66%, 2,790 B free)**;
  **RAM 448,544 / 450,560 B (99.55%, 2,016 B free)**.
- Loader unchanged: 53,672 B, sha256
  `fee2b4dc0e0da88789f9db8d1aa648c187e7336fe4e8bd3388261b82dd68a010`.
- Flashed via app shell `recovery` → loader CDC recovery `2FE3:0110`:
  `build/custom-fw/update-app-wifi-udp-2026-12-18.log` shows 824,588 B uploaded
  in 69.8 s, reset response `{'op': 3, 'group': 0, 'id': 5, 'rc': 0}`.

## Hardware verification

### Association + DHCP + bidirectional UDP (`wifi-sta-udp-final-2026-12-18.log`)

```text
--- pre wlanstatus
WLANSTATUS probe_rc=0 state=0 ssid= chan=0 rssi=0 sec=0 ip=-
--- wlansta
WLANSTA_CONNECT_BEGIN ssid=Airtel_kush_8093 sec=psk request_rc=0
WLANSTA_CONNECT_RESULT wait_rc=0 done=1 status=9 connected=1
WLANSTA_DHCP wait_rc=0 bound=1 ip=192.168.1.36
WLANSTA_DONE ok=1 stage=dhcp ssid=Airtel_kush_8093 ip=192.168.1.36
--- post wlanstatus
WLANSTATUS probe_rc=0 state=9 ssid=Airtel_kush_8093 chan=40 rssi=-54 sec=1 ip=192.168.1.36
--- wlanudp
HOST_UDP_RX from=192.168.1.36:60815 data=b'pendant-wifi-udp-echo-2'
HOST_UDP_TX to=192.168.1.36:60815 data=b'ECHO:pendant-wifi-udp-echo-2'
WLANUDP dst=192.168.1.15:39000 sent=23 poll_rc=1 recv=28 reply=ECHO:pendant-wifi-udp-echo-2 rc=0
--- final wlanstatus
WLANSTATUS probe_rc=0 state=9 ssid=Airtel_kush_8093 chan=40 rssi=-55 sec=1 ip=192.168.1.36
UDP_ECHO_RX_COUNT 1
```

This verifies on hardware:

- WPA2-Personal STA association to a real AP (`request_rc=0`, `state=9`
  `WIFI_STATE_COMPLETED`, channel 40, RSSI ~-54 dBm, security `sec=1`).
- DHCPv4 bind: device obtained `192.168.1.36`.
- Native Zephyr IPv4/UDP socket send/receive through the nRF7002 offloaded STA
  interface: device sent `pendant-wifi-udp-echo-2` from
  `192.168.1.36:60815` to host `192.168.1.15:39000`, host responder echoed it,
  and `wlanudp` received `ECHO:pendant-wifi-udp-echo-2` (`sent=23 poll_rc=1
  recv=28 rc=0`). Host UDP responder: `build/custom-fw/udp_echo_test.py`.

### Cold-reboot regression (`wifi-udp-reboot-regression-2026-12-18.log`)

```text
--- netstatus
net ipc magic=0x4e455431 (NET1) count=14; pcd=0x00000000; extdomain=0x00000012
--- wlanpatch info
WLANPATCH_INFO off=0xe8000 size=98304 sig=0xdead1eaf images=4 version=0x01020e09 flags=0x1 len=87470 hash=589d3a74 rc=0
--- wlanstatus
WLANSTATUS probe_rc=0 state=0 ssid= chan=0 rssi=0 sec=0 ip=-
--- micsegment list
MICSEGMENT_ENTRY slot=0 seq=1 kind=1 frames=15 packets=16 samples=4800 payload_len=1168 payload_crc=0xdf7ff15a header_crc=0xbf7e358c created_ms=10519 flash_offset=0x0de000 crc_ok=1
MICSEGMENT_LIST count=1 max_seq=1 slots=5
--- wlanscan
WLANSCAN_DONE results=12 scan_status=0 scan_done=1 wait_rc=0 rc=0
--- micsync 1
MICSYNC_PAGE 1 1 1164 16
MICSYNC_DONE pages=1 packets=16 skipped=0 errors=0 rc=0
```

The full stock BLE envelope/protobuf test was rerun on this final app
(`build/custom-fw/ble-proto-bleak-test-final-2026-12-18.log`):

```text
connected= True mtu= 247
STORAGE env_idx=1 frags=6 raw_len=1164 ingest=2 session=1 run=1 seq=1 index=1 page_len=1148 chunks=18 audio=16 packets=16 pkts_len60=16 toc_celt=16 num_frames=[1, 1]
BATCH_OK= True
RT_MSGS 13
  RT[0] env_idx=2 frags=1 raw_len=75 stream=1 first=0 ts=9537 opus_len=60 toc=0xb8 sizes=[320]
  RT[12] env_idx=14 frags=1 raw_len=75 stream=1 first=12 ts=9778 opus_len=60 toc=0xb8 sizes=[320]
RT_OK= True
RT_AFTER_STOP_MSGS= 0
BLE_TEST_RC= 0
FINAL_RC= 0
```

So the final app still boots both cores (`NET1` heartbeat), persists the RPU
patch and stored audio, scans real Wi-Fi BSSes, streams stock BLE batch/live
audio, and has clean `wlansta`/DHCP/`wlanudp` end-to-end evidence.

## Notes / remaining hardening

- Wi-Fi credentials are not persisted across reboot (owner can re-run
  `wlansta` or future work can store credentials in protected settings).
- BLE GATT is still open (no SMP bonding/encryption); recipient-key enrollment
  UX and HPKE→stock `EncryptedBytes` mapping remain optional hardening.
- `DeleteFlashPage` does not erase the local segment store.
