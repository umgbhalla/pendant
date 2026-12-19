# Pendant SWD tools

These tools target the desk unit `CEEC651DF709FDA6` with CMSIS-DAP, 1.8 V VTref and 125 kHz SWD. They require a valid read through each AHB access port. See the [flash plan](../../docs/archive/history/astra-firmware-plan.md) for wiring, signing, and partitions. Keep power stable while either core is halted.

## Local setup and offline checks

From the repo root:

```sh
uv venv dumps/swd/.venv
uv pip install --python dumps/swd/.venv/bin/python pyocd==0.47.0 cryptography==51.0.1
dumps/swd/.venv/bin/pyocd pack install nrf5340_xxaa
dumps/swd/.venv/bin/python tools/swd/backup.py --check-tools
```

The installed Nordic nRF Device Family Pack is **8.44.1**. The version check loads local package metadata and looks for that pack in the managed cache. It opens no probe. The sessions attach without reset, use `auto_unlock=False`, skip pyOCD's unlock and flash algorithm setup, and disable pack debug sequences and project/user config. [pyOCD session options](https://pyocd.io/docs/options.html)

## Backup and compare

The following backup command is for a future authorized wired session. It halts both cores, reads each region twice and resumes cores that were running. Each successful snapshot has a unique private directory under `dumps/swd/`. A complete snapshot includes both internal flashes, both UICR pages, both FICR pages and a SHA-256 manifest. NAND needs a separate backup.

```sh
dumps/swd/.venv/bin/python tools/swd/backup.py --probe CMSIS_DAP_SERIAL
dumps/swd/.venv/bin/python tools/swd/verify.py dumps/swd/SNAPSHOT
dumps/swd/.venv/bin/python tools/swd/verify.py dumps/swd/SNAPSHOT --against dumps/swd/SECOND_SNAPSHOT
```

## Plan and flash

The tool accepts the proposed stock-offset layout (APP header `0x14000`, NVS starts at `0xF7000`) and the [built RePendant layout](../../docs/archive/history/firmware-build.md) (APP header `0x20000`, NVS starts at `0xF8000`). The four write stages are B0N/provision, signed HCI, MCUboot and signed APP. The HCI check also reads the original HCI HEX from the same build. It verifies the signature, the signed bytes and the provisioned key hash. The APP check verifies the BIN and HEX signatures independently, compares their signed payloads and checks that the loader embeds the matching public key. Sysbuild signs the two files separately, so the signature records can differ.

```sh
dumps/swd/.venv/bin/python tools/swd/flash.py \
  --build build/openpendant \
  --app-pubkey dumps/keys/pendant-app-ec256.pub.pem \
  --net-pubkey dumps/keys/pendant-net-ec256.pub.pem
```

The command above verifies only the artifacts. Add `--snapshot dumps/swd/SNAPSHOT` for an offline flash plan. Planning stops if an intended change would overwrite a populated word or if the new APP NVS area is populated. For a future authorized wired session, add `--apply --probe CMSIS_DAP_SERIAL` only after the offline plan passes. The script compares a live read of all six regions with the verified snapshot before programming. It uses pyOCD's per-core MEM-AP to write aligned words through the nRF5340 NVMC in write mode. This avoids the pack's network flash algorithm and its reported sector metadata issue. The script verifies both full flash banks plus UICR/FICR after programming. It leaves both cores halted on completion or failure after the halt. The operator controls any subsequent reset.

The no-erase check admits only changed words with erased preimages. It is expected to stop on an ordinary replacement of populated stock firmware. These tools have no recover, reset, chip-erase or sector-erase entry point. [Nordic NVMC rules](https://docs.nordicsemi.com/r/bundle/ps_nrf5340/page/nvmc.html)
