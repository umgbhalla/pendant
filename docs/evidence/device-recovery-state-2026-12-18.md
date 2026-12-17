# Hardware recovery state (2026-12-18)

- Port: `/dev/cu.usbmodem1101` — Pendant VID:PID=`2FE3:0100` SER=`CEEC651DF709FDA6`
- Action: main session ran `mcuboot erase 5` via app shell (owner-authorized staged hardware test); loader untouched, app primary erased.
- macOS Accessory Security prompt was the gate (no physical replug); owner clicked Allow and set auto-allow.
- Recovery state query output:

```text
{'images': [{'image': 1, 'bootable': 245, 'confirmed': 245, 'active': 245, 'slot': 0, 'version': '0.0.0'}], '_group': 1, '_id': 0}
```
