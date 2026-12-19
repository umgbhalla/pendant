# firmware-build task (local opus 5.5 on nemesis)

> **Historical task brief (archive).** Superseded by current trackers in [GOAL.md](../../../GOAL.md) and [docs/README.md](../../README.md).

Owner's Limitless Pendant (nRF5340/Zephyr/MCUboot), legit RE of owner's own device. Build our own custom firmware from source so we can run what we want. LOCAL only; do NOT touch /dev/cu.usbmodem101 or the BLE device (another process owns it). Light installs OK. Do not git commit (owner reviews).

Repo: /Users/zeus/hub/pendant. Read CLAUDE.md, docs/reference/our-unit-state.md, docs/archive/exploit/prior-art-flashing.md first.

Reference firmware: refs/COREkunas__RePendant (OpenPendant, Apache-2.0, nRF Connect SDK v3.4.0, board defs independent_firmware/boards/openpendant/open_pendant). Read its docs/BUILDING.md + HARDWARE.md.

Do:
1. Set up the NCS v3.4.0 toolchain locally (west + Zephyr SDK; use nrfutil toolchain-manager or west init per RePendant BUILDING.md). Record exact commands in docs/archive/history/firmware-build.md.
2. Build the RePendant/OpenPendant firmware image from source for the openpendant board, with OUR OWN MCUboot signing keys (generate an EC256 key, document it; key stays in dumps/, gitignored). Produce the signed app + MCUboot + net-core images.
3. If the full build is blocked (missing SDK pieces, private components), fall back to building a minimal Zephyr nRF5340 app (hello_world + MCUboot) for the board to prove the toolchain + signing + image layout end to end.
4. Write docs/archive/history/firmware-build.md: exact steps, versions, what built, image paths/sizes/offsets, our key handling, and any blockers with the realistic next step. Leave build artifacts under build/ (gitignored) and note their paths.

End with a <=20 line summary of what built and where the images are.