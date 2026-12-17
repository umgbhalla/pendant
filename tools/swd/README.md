# Pendant SWD tools

These tools target the desk unit `CEEC651DF709FDA6` with CMSIS-DAP, 1.8 V VTref and 125 kHz SWD. They require a valid read through each AHB access port. See the [flash plan](../../docs/astra-firmware-plan.md) for wiring, signing, and partitions. Keep power stable while either core is halted.

## Local setup and offline checks

From the repo root:

```sh
uv venv dumps/swd/.venv
uv pip install --python dumps/swd/.venv/bin/python pyocd==0.47.0 cryptography==51.0.1
dumps/swd/.venv/bin/pyocd pack install nrf5340_xxaa
dumps/swd/.venv/bin/python tools/swd/backup.py --check-tools
```

The installed Nordic nRF Device Family Pack is **8.44.1**. The version check loads local package metadata and looks for that pack in the managed cache. It opens no probe. The sessions use `auto_unlock=False`, attach without reset, and disable pack debug sequences and project/user config. [pyOCD session options](https://pyocd.io/docs/options.html)

## Backup and compare

The following backup command is for a future authorized wired session. It halts both cores, reads each region twice and resumes cores that were running. Each successful snapshot has a unique private directory under `dumps/swd/`. A complete snapshot includes both internal flashes, both UICR pages, both FICR pages and a SHA-256 manifest. NAND needs a separate backup.

```sh
dumps/swd/.venv/bin/python tools/swd/backup.py --probe CMSIS_DAP_SERIAL
dumps/swd/.venv/bin/python tools/swd/verify.py dumps/swd/SNAPSHOT
dumps/swd/.venv/bin/python tools/swd/verify.py dumps/swd/SNAPSHOT --against dumps/swd/SECOND_SNAPSHOT
```

## Plan and flash

Use the owner-key build with the APP header at `0x14000` and vectors at `0x14200`. The stock-layout build must use the partition adjustments in the flash plan. A vanilla RePendant build starts at `0x20000` and fails this check. The four write stages are B0N/provision, signed HCI, MCUboot and signed APP. The HCI check also reads the original HCI HEX from the same build. It verifies the signature, the signed bytes and the provisioned key hash. The APP check verifies the signed BIN, compares it with HEX, and checks that the loader embeds the matching public key.

```sh
dumps/swd/.venv/bin/python tools/swd/flash.py \
  --snapshot dumps/swd/SNAPSHOT --build /path/to/stock-layout-build \
  --app-pubkey /path/to/app-p256.pub.pem --net-pubkey /path/to/net-p256.pub.pem
```

The command above is offline. It exits before probe discovery if an intended change would overwrite a populated word or if the new APP NVS area is populated. For a future authorized wired session, add `--apply --probe CMSIS_DAP_SERIAL` only after the offline plan passes. The script compares a live read of all six regions with the verified snapshot before programming. It uses pyOCD's per-core MEM-AP to write aligned words through the nRF5340 NVMC in write mode, which avoids the pack's network flash algorithm and its reported sector metadata issue. It verifies both full flash banks plus UICR/FICR after programming. It leaves both cores halted on completion or failure after the halt. The operator controls any subsequent reset.

The no-erase check admits only changed words with erased preimages. It is expected to stop on an ordinary replacement of populated stock firmware. These tools have no recover, reset, chip-erase or sector-erase entry point. [Nordic NVMC rules](https://docs.nordicsemi.com/r/bundle/ps_nrf5340/page/nvmc.html)
