# Device baseline (safe read-only)
Date: 2026-12-17 23:00:29 IST
Port: `/dev/cu.usbmodem1101`
Method: `tools/usb/pendant_shell.py` `PendantShell.cmd()` — read-only commands only; no writes.

```text
$ device list
g state set to NOT_RECORDING
uart:~$ device list
devices:
- clock@5000 (READY)
- gpio@842800 (READY)
- gpio@842500 (READY)
- entropy_bt_hci (READY)
- crypto@50844000 (READY)
- watchdog@18000 (READY)
- cdc_acm_uart0 (READY)
- mbox@2a000 (READY)
- ipc0 (READY)
- flash-controller@39000 (READY)
- i2c@9000 (READY)
- pwm@21000 (READY)
- spi@a000 (READY)
- nand_flash@0 (READY)
- bq27427@55 (READY)
- lsm6dsm@6a (READY)

$ dev ver
APP-VERSION: 1.1.5 0e21a768aec0

$ dev get_bt_name
Bluetooth name: Pendant

$ kernel version
Zephyr version 3.5.99

$ kernel uptime
Uptime: 85597201 ms

$ kernel heap
free:           19268
allocated:      632
max. allocated: 632

$ kernel threads
Scheduler: 60 since last call
Threads:
 0x20068a00 rpc       
	options: 0x0, priority: 14 timeout: 73
	state: suspended, entry: 0x2006854b
	Total execution cycles: 102896 (0 %)
	stack size 4096, unused 3132, usage 964 / 4096 (23 %)

 0x20068800 ours      
	options: 0x0, priority: 14 timeout: 24815
	state: suspended, entry: 0x2006824b
	Total execution cycles: 1126 (0 %)
	stack size 4096, unused 3996, usage 100 / 4096 (2 %)

 0x20005ac0           
	options: 0x0, priority: 0 timeout: 0
	state: pending, entry: 0x4fc85
	Total execution cycles: 17299 (0 %)
	stack size 1024, unused 668, usage 356 / 1024 (34 %)

 0x20007b78 BT RX     
	options: 0x0, priority: -8 timeout: 654913
	state: pending, entry: 0x4fc85
	Total execution cycles: 1143 (0 %)
	stack size 2200, unused 1044, usage 1156 / 2200 (52 %)

 0x20007a70 BT TX     
	options: 0x0, priority: -9 timeout: 0
	state: pending, entry: 0x39389
	Total execution cycles: 22119 (0 %)
	stack size 1024, unused 692, usage 332 / 1024 (32 %)

 0x20003ac8 storage_thread_handle
	options: 0x0, priority: 3 timeout: 12120
	state: pending, entry: 0x1f0a1
	Total execution cycles: 6205580 (0 %)
	stack size 4096, unused 3116, usage 980 / 4096 (23 %)

 0x200039c0 poll_thread_handle
	options: 0x0, priority: 1 timeout: 5859
	state: pending, entry: 0x1e1fd
	Total execution cycles: 3582838 (0 %)
	stack size 2048, unused 652, usage 1396 / 2048 (68 %)

 0x200056c8 ble_write_thread_id
	options: 0x0, priority: 8 timeout: 3051
	state: suspended, entry: 0x22dd5
	Total execution cycles: 92986 (0 %)
	stack size 8192, unused 4340, usage 3852 / 8192 (47 %)

 0x20003870 audio_thread_handle
	options: 0x0, priority: 2 timeout: 36573
	state: pending, entry: 0x1a7d5
	Total execution cycles: 477919363 (17 %)
	stack size 20480, unused 2348, usage 18132 / 20480 (88 %)

 0x200078c0 mcumgr smp
	options: 0x0, priority: 3 timeout: 0
	state: pending, entry: 0x4fc85
	Total execution cycles: 0 (0 %)
	stack size 4608, unused 4404, usage 204 / 4608 (4 %)

 0x20008120 usbd_workq
	options: 0x0, priority: -1 timeout: 0
	state: pending, entry: 0x4fc85
	Total execution cycles: 7267806 (0 %)
	stack size 1024, unused 28, usage 996 / 1024 (97 %)

 0x200084d0 sysworkq  
	options: 0x0, priority: -1 timeout: 38064
	state: pending, entry: 0x4fc85
	Total execution cycles: 3470 (0 %)
	stack size 4096, unused 3084, usage 1012 / 4096 (24 %)

 0x200065f0 usbworkq  
	options: 0x0, priority: -1 timeout: 0
	state: queued, entry: 0x4fc85
	Total execution cycles: 19745921 (0 %)
	stack size 1024, unused 732, usage 292 / 1024 (28 %)

*0x20006718 shell_uart
	options: 0x0, priority: 14 timeout: 9844
	state: queued, entry: 0x330bd
	Total execution cycles: 6332924 (0 %)
	stack size 8192, unused 4452, usage 3740 / 8192 (45 %)

 0x20005bf8 logging   
	options: 0x0, priority: 14 timeout: 0
	state: pending, entry: 0x2e689
	Total execution cycles: 87452 (0 %)
	stack size 2048, unused 908, usage 1140 / 2048 (55 %)

 0x20008278 idle      
	options: 0x1, priority: 15 timeout: 0
	state: , entry: 0x4f241
	Total execution cycles: 2273537017 (81 %)
	stack size 320, unused 268, usage 52 / 320 (16 %)

 0x20008380 main      
	options: 0x1, priority: 13 timeout: 404
	state: pending, entry: 0x4e551
	Total execution cycles: 1560092 (0 %)
	stack size 8192, unused 6300, usage 1892 / 8192 (23 %)

$ mcuboot_info stored_images_info


$ battery info
4288 mV  78 mA  34 C  100%  223 mAh

$ config list
server_name: 
port_num: 
upload_method: STREAM
upload_period_sec: 300
ingest_token: 
should_store_raw_mic_data: false
beamforming_direction: 0
should_output_manual_beamforming: false
should_output_uncompressed_beamforming: false
should_output_raw_pdm_data: false
should_output_raw_omni_data: false
vad_threshold_ms: 5000
led_brightness: 78
allow_recording_on_usb: false
sync_mode: 1
show_vad_status_led: false
show_debug_led: false

$ settings list
its/0000000000000101
bt/name
bt/hash
bt/keys/fcb2143ce3a90
bt/ccc/fcb2143ce3a90
bt/sc/fcb2143ce3a90

$ storage status
@START
@DEVICE_ID 14910403645689953702
@DEVICE_HEX_ID CEEC651DF709FDA6
@TIME 1797528630
@STORAGE_VERSION 4
@STORAGE_INSTANCE 9576203003174713918
@STORAGE_RUN 2
@STORAGE_SESSION 1193
@OLDEST 0
@NEWEST 21912
@FREE_PAGES 73319
@TOTAL_PAGES 95232
@END

$ storage state
Storage State:
  version=4
  instance=0x84e581e4fd41fa3e
  run=2
  timestamp=1797528623
  sync_count=11628
  session=1193

Storage Area 0:
  type=0
  start_page=0, num_page=16
  seq=0
  page_oldest=0
  page_newest=0

Storage Area 1:
  type=2
  start_page=512, num_page=256
  seq=0
  page_oldest=0
  page_newest=0

Storage Area 2:
  type=2
  start_page=768, num_page=95232
  seq=21913
  page_oldest=0
  page_newest=21913

$ flash status
uart:~$ [20:42:37.889,038] <inf> scheduler_ble: Setting charge LED (GREEN)
uart:~$ [20:42:37.889,038] <inf> scheduler_ble: Recording while charging, LED alternating colors
uart:~$ [20:42:55.105,102] <inf> storage: Session num:891 started with err:0
uart:~$ [20:42:55.106,292] <inf> scheduler_ble: Recording state set to RECORDING
uart:~$ [20:42:55.106,323] <inf> scheduler_ble: Setting charge LED (GREEN)
uart:~$ [20:42:55.106,323] <inf> scheduler_ble: Recording while charging, LED alternating colors
uart:~$ [20:43:04.107,238] <inf> storage: Session num:892 started with err:0
uart:~$ [20:43:04.107,330] <inf> scheduler_ble: Recording state set to NOT_RECORDING
uart:~$ [20:43:04.107,360] <inf> scheduler_ble: Setting charge LED (GREEN)
uart:~$ [20:43:04.107,391] <inf> scheduler_ble: Recording while charging, LED alternating colors
uart:~$ [20:43:06.424,499] <inf> storage: Session num:893 started with err:0
uart:~$ [20:43:06.425,689] <inf> scheduler_ble: Recording state set to RECORDING
uart:~$ [20:43:06.425,720] <inf> scheduler_ble: Setting charge LED (GREEN)
uart:~$ [20:43:06.425,750] <inf> scheduler_ble: Recording while charging, LED alternating colors
uart:~$ [20:43:30.447,357] <inf> storage: Session num:894 started with err:0
uart:~$ [20:43:30.459,259] <inf> scheduler_ble: Recording state set to NOT_RECORDING
uart:~$ [20:43:30.459,320] <inf> scheduler_ble: Setting charge LED (GREEN)
uart:~$ [20:43:30.459,320] <inf> scheduler_ble: Recording while charging, LED alternating colors
uart:~$ [20:43:31.743,225] <inf> storage: Session num:895 started with err:0
uart:~$ [20:43:31.744,415] <inf> scheduler_ble: Recording state set to RECORDING
uart:~$ [20:43:31.744,445] <inf> scheduler_ble: Setting charge LED (GREEN)
uart:~$ [20:43:31.744,445] <inf> scheduler_ble: Recording while charging, LED alternating colors
uart:~$ [20:44:51.238,159] <inf> storage: Session num:896 started with err:0
uart:~$ [20:44:51.238,250] <inf> scheduler_ble: Recording state set to NOT_RECORDING
uart:~$ [20:44:51.238,281] <inf> scheduler_ble: Setting charge LED (GREEN)
uart:~$ [20:44:51.238,311] <inf> scheduler_ble: Recording while charging, LED alternating colors
uart:~$ [20:44:52.200,744] <inf> storage: Session num:897 started with err:0
uart:~$ [20:44:52.201,934] <inf> scheduler_ble: Recording state set to RECORDING
uart:~$ [20:44:52.201,965] <inf> scheduler_ble: Setting charge LED (GREEN)
uart:~$ [20:44:52.201,965] <inf> scheduler_ble: Recording while charging, LED alternating colors
uart:~$ [20:44:57.701,416] <inf> storage: Session num:898 started with err:0
uart:~$ [20:44:57.701,538] <inf> scheduler_ble: Recording state set to NOT_RECORDING
uart:~$ [20:44:57.701,568] <inf> scheduler_ble: Setting charge LED (GREEN)
uart:~$ [20:44:57.701,568] <inf> scheduler_ble: Recording while charging, LED alternating colors
uart:~$ [20:44:57.915,496] <inf> storage: Session num:899 started with err:0
uart:~$ [20:44:57.916,687] <inf> scheduler_ble: Recording state set to RECORDING
uart:~$ [20:44:57.916,717] <inf> scheduler_ble: Setting charge LED (GREEN)
uart:~$ [20:44:57.916,717] <inf> scheduler_ble: Recording while charging, LED alternating colors
uart:~$ [20:45:14.911,071] <inf> storage: Session num:900 started with err:0
uart:~$ [20:45:14.911,193] <inf> scheduler_ble: Recording state set to NOT_RECORDING
uart:~$ [20:45:14.911,224] <inf> scheduler_ble: Setting charge LED (GREEN)
uart:~$ [20:45:14.911,224] <inf> scheduler_ble: Recording while charging, LED alternating colors

$ ftl status
cheduler_ble: Recording while charging, LED alternating colors
uart:~$ ftl status

Journal Status:
Config: lo2_page_size=12, log2_ppb=6, num_blocks=2048
Page Buff Addr: 
log_ppc: 4
epoc: 12
flags: 1
bb_current=0, bb_last=0
tail_sync=108528, tail=108528, head=2869, root=2868
recover_next=-1, recover_root=-1, recover_meta=-1
gc_ratio=4, count=21917

$ ftl get_size
FTL Journal Capacity: 122820 Pages
FTL Journal Size: 23825 Pages
FTL Map Capacity: 97744 Pages
FTL Map Size: 21917 Pages

$ date get
2026-12-17 17:30:31 UTC

$ time uptime
Uptime: 85599041 ms

$ time synced
Clock synced: true

$ crypto get_keys
Device public key: BI1dH964J4UCAYdbNsqF7KfNAFKTO8k9z3V+PwARxbAUc4Pa6y7eiZY/fOse7USAJ2lR/VJp0GhzyU+7N/l2kHQ=
No server public key

$ devmem 0xe000ed08
Using data width 32
Read value 0x14200
uart:~$ [20:45:25.230,041] <inf> storage: Session num:902 started with err:0
uart:~$ [20:45:25.230,163] <inf> scheduler_ble: Recording state set to NOT_RECORDING
uart:~$ [20:45:25.230,194] <inf> scheduler_ble: Setting charge LED (GREEN)
uart:~$ [20:45:25.230,194] <inf> scheduler_ble: Recording while charging, LED alternating colors
uart:~$ [20:45:37.073,455] <inf> storage: Session num:903 started with err:0
uart:~$ [20:45:37.074,615] <inf> scheduler_ble: Recording state set to RECORDING
uart:~$ [20:45:37.074,645] <inf> scheduler_ble: Setting charge LED (GREEN)
uart:~$ [20:45:37.074,676] <inf> scheduler_ble: Recording while charging, LED alternating colors
uart:~$ [20:45:42.589,599] <inf> storage: Session num:904 started with err:0
uart:~$ [20:45:42.589,721] <inf> scheduler_ble: Recording state set to NOT_RECORDING
uart:~$ [20:45:42.589,752] <inf> scheduler_ble: Setting charge LED (GREEN)
uart:~$ [20:45:42.589,752] <inf> scheduler_ble: Recording while charging, LED alternating colors
uart:~$ [20:45:52.392,700] <inf> storage: Session num:905 started with err:0
uart:~$ [20:45:52.393,890] <inf> scheduler_ble: Recording state set to RECORDING
uart:~$ [20:45:52.393,920] <inf> scheduler_ble: Setting charge LED (GREEN)
uart:~$ [20:45:52.393,920] <inf> scheduler_ble: Recording while charging, LED alternating colors
uart:~$ [20:47:13.255,523] <inf> storage: Session num:906 started with err:0
uart:~$ [20:47:13.255,676] <inf> scheduler_ble: Recording state set to NOT_RECORDING
uart:~$ [20:47:13.255,706] <inf> scheduler_ble: Setting charge LED (GREEN)
uart:~$ [20:47:13.255,706] <inf> scheduler_ble: Recording while charging, LED alternating colors
uart:~$ [20:47:16.754,058] <inf> storage: Session num:907 started with err:0
uart:~$ [20:47:16.755,249] <inf> scheduler_ble: Recording state set to RECORDING

$ devmem 0x50003600
4.374,023] <inf> scheduler_ble: Recording state set to NOT_RECORDING
uart:~$ devmem 0x50003600
Using data width 32
Read value 0x115

$ devmem 0x50003604
Using data width 32
Read value 0x115

```
