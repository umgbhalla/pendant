# Local client — runbook

> **Paused/deprioritized (owner, 2026-12-19).** Limitful integration/UI is not a priority; current minimal host direction is [host-vault.md](../../host-vault.md) and KB feed is [kb-integration.md](../../kb-integration.md).

Engine: **limitful** — our fork [`umgbhalla/limitful`](https://github.com/umgbhalla/limitful) of
`andreibondarev/limitful` (MIT), checked out as the `vendor/limitful` git submodule and installed
editable into `.venv`. It is ours to edit. Covers every recording feature + the Lifelog UI,
fully local, no Limitless account.

## Verified on our unit (2026-12-17, nemesis)
- `limitful scan` → `Pendant rssi -41 dBm` (addr B71042F6-… — macOS CoreBluetooth UUID, not the BLE MAC).
- GATT matches: service 632de001, TX e002, RX e003. Protocol field numbers from 1.1.20; our unit is 1.1.5 — confirmed reachable, command-number parity still to verify against audio.

## Setup (done)
```sh
git submodule update --init --recursive
uv venv --python 3.13 .venv
. .venv/bin/activate
uv pip install -e ./vendor/limitful
```

## Daily use
```sh
. .venv/bin/activate
limitful scan                 # find it (passive, safe)
limitful status               # battery, storage pages, set --brightness
limitful sync                 # download stored audio over BLE (non-destructive)
limitful transcribe           # local Whisper
limitful digest               # titles + summaries (needs Claude/Ollama; off by default)
limitful serve                # Lifelog web UI: browse, play, search, ask
limitful watch                # background: keep syncing + transcribing
```

## Pairing (one-time, has a side effect — see below)
The pendant holds ONE bond. Pairing this Mac moves the bond off the phone.
- **Erase-free** (keeps stored recordings): USB `forget` then BLE pair.
  Needs exclusive access to /dev/cu.usbmodem101 — any serial-shell session must release it first.
- **BLE-only pair**: requires entering pairing mode, which factory-resets and ERASES stored audio.

## Safety
- `sync` / download never deletes. Only `pause`, `resume --free`, and explicit ack send command 7 (delete).
- Never run `limitful pause` or anything that frees pages until recordings are synced + backed up.
