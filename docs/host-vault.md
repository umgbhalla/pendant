# Host vault — thin Mac ingest and KB feed

Status: **active contract + plan** (2026-12-19). `[PROTOTYPE]` means existing
helper scripts only; `[PLAN]` means not built yet. The host companion UI/search
project (`Limitful` / `pendantd`) remains **deprioritized** (owner 2026-12-19).
This document describes only the minimal local pipeline needed to turn pendant
recordings into durable local audio and KB feed packets.

## 1. Responsibilities

The Mac host is the owner's key custodian and local "brain" after capture:

1. **Drain sealed records** from the pendant (USB first; BLE control/Wi-Fi bulk
   later), verify integrity/sequence, de-duplicate, and ACK only after durable
   local storage. Never evict unsynced data before ACK.
2. **Custody the owner private key.** Recommended: macOS Keychain / Secure
   Enclave-backed key; device holds only the public key. Never put keys,
   credentials or raw private audio in Git or `docs/`.
3. **Decrypt + decode** sealed OPNDES1/OPNDOP1 records to local raw audio and
   verify frame/sample counts; retain sealed originals if desired for audit.
4. **Local transcription** with Whisper (`whisper.cpp` / local CLI), preserving
   segment timestamps, language/confidence caveats, and the label
   `automatic transcription, not human-verified`.
5. **Moment assembly**: align star markers, duration, session/sequence, device
   ID, battery/status and optional IMU context; produce a local manifest.
6. **KB feed packet**: Markdown source note + JSON manifest + hashes for Beam;
   raw audio remains in the local vault.

Explicitly out of scope in this phase: search/recall UI, embeddings/local LLM
memory app, phone-sync app, cloud STT/LLM, real virtual-microphone HAL.

## 2. Existing helper surface (`[PROTOTYPE]`)

| Tool | Use |
|---|---|
| `tools/usb/pendant_shell.py` | Serialized USB CDC shell access (one client lock) |
| `tools/usb/nand_read_backup.py`, `nand_scratch_run.py` | Read-only NAND backup and scratch-test manifest gate |
| `tools/audio/sealed_read.py` | Fetch sealed record, host HPKE open, validate container, decode WAV/Ogg |
| `tools/audio/memo_export.py` | Local memo export/transcript helper |
| `tools/host/pendantctl.py`, `tools/audio/pendant_mic.py` | Minimal status/USB audio bridge helpers |
| `tools/audio/moment_bench.py` | Bench capture/drain/verify harness |

New host work should build on these rather than recreating parallel stacks.

## 3. Proposed local vault layout (`[PLAN]`)

Keep outside Git (for example `~/PendantVault/` or app Support dir, message
level depends on OS backup choice):

```text
vault/
  device-<id>/
    key/owner.pub                  # public key; private key in Keychain/SE
    incoming/                      # sealed records (OPNDES1) from device
    audio/<date>/<session>-<seq>.ogg|wav
    transcripts/<date>/<session>-<seq>.md
    moments/<date>/<session>.json  # manifest: duration, stars, IMU context, hashes
    sync-cursors.json              # drained/ACKed sequence cursors per device
    feed/outbox/                   # KB packets waiting to upload to Beam
```

Manifest fields (minimum): `device_id`, `firmware_version`, `session`,
`seq`, `captured_at` (if time anchor known; otherwise omit/approximate),
`duration_ms`, `frames`, `samples`, `sha256(sealed)`, `sha256(audio)`,
`star_markers[]`, `transcript_path`, `transcript_model`, `imu_summary?`,
`vault_audio_path` (never committed).

## 4. Processing loop

```text
pendant sealed records ──USB/BLE/Wi-Fi──▶ incoming/ ──verify+ACK──▶ audio decode
        │                                                      │
        │                                                      ├─ local whisper → transcript
        │                                                      └─ stars/IMU manifest
        ▼
feed/outbox/<moment-id>.md + manifest.json ──ssh/rsync──▶ beam KB feeder
```

- **Idempotent**: key every record by `(device_id, session, seq)`;
  reprocessing must not duplicate vault entries or KB source pages.
- **Failure policy**: corrupt/truncated record stays quarantined with visible
  error; never ACK unreadable data; never delete device copy until verified.
- **Time**: device has no battery RTC; host provides wall-clock anchor on
  connect; records always carry monotonic sequence/capture offset.
- **Privacy**: no telemetry; local-only speech-to-text; only derived transcript
  source note goes to the private KB per owner request. Raw audio upload to KB
  is off by default (selected starred clips can be attached separately via KB
  LFS if the owner chooses).

## 5. KB feed packet contract

One packet per moment/recording (see [kb-integration.md](kb-integration.md) for
Beam handling and schema):

- `sources/pendant/YYYY/<session>-<seq>.md` — provenance frontmatter, metadata,
  star markers, transcript text/links, explicit limitations.
- `manifest.json` — machine-readable copy of the fields above plus SHA-256 and
  KB relative audio reference (vault path only; never raw bytes).
- A short dated `inbox/inbox.md` pointer only when the capture is meaningful or
  unclear (not every silent segment).

## 6. Milestones

- **M1 (next):** one existing sealed memo → local decode → local transcript →
  feed packet → Beam `sources/pendant/` page → verified via `kb-mcp` search.
- **M2:** repeatable daemon/CLI loop with sync cursors, retries, de-dup,
  unreadable-record quarantine and a one-command manual run.
- **M3:** reviewed KB synthesis pass (links to people/projects/devices/timeline)
  and inbox promotion; optional daily digest.
