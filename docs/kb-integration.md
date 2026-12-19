# KB integration — Beam KB and `kb-mcp` feed

Status: **inspected on Beam 2026-12-19; integration plan not built yet**.
Read [host-vault.md](host-vault.md) for the host side and
[architecture.md](architecture.md) for system context.

## 1. Verified Beam setup (2026-12-19, via `ssh beam`)

- Host: `beam-8.local`, user `beam` (SSH via Tailscale `ssh beam`).
- **KB repo:** `/Users/beam/hub/kb` — private Git repository (`umgbhalla/kb`,
  `main`) with ~165 Markdown pages at depth ≤2: `people/`, `projects/`,
  `devices/`, `orders/`, `topics/`, `sources/`, `timeline/`, `inbox/`,
  `system/`, `workflows/`, `.workflow/`. It has active uncommitted acquisition
  changes from other agents/collectors — do not bulk-stage or rewrite unrelated
  paths.
- **KB conventions:** `AGENTS.md`, `KNOWLEDGE.md`, `system/intake.md`,
  `system/schema.md`; detailed facts belong in one canonical home, unclear
  intake goes to `inbox/inbox.md` with date + source pointer, originals/evidence
  under `sources/<channel>/`, explicit-path commits only, no secrets in KB/Git.
  Existing transcript example:
  `projects/brace-laxmi-transcript-2026-12-13.md` (automatic local Whisper
  transcript with uncertainty marked). No pendant/voice source convention or
  pendant device page exists yet.
- **KB MCP server:** `/Users/beam/hub/kb-mcp`, launchd
  `xyz.umgbhalla.kb-mcp` (`.venv/bin/kb-mcp serve`), cloudflared tunnel
  `xyz.umgbhalla.kb-mcp-tunnel` → `https://kb.umgbhalla.xyz/mcp`.
  Non-secret env values inspected: `KB_ROOT=/Users/beam/hub/kb`,
  `KB_ENABLE_WRITES=1`, `KB_RESOURCE_URL=https://kb.umgbhalla.xyz/mcp`;
  remote sync target `KB_SYNC_REMOTE=git@github.com:umgbhalla/kb.git` (from
  plist). Auth: OAuth owner flow, API keys (`kb-mcp auth key NAME`), client
  credentials. Avoid printing tokens/credentials.
- **MCP capabilities relevant here:** `sdk.kb` (`find`, `locate`, `search`,
  `read`, `read_many`, `sections`, `links`, `related`, `timeline`), `fs` read +
  `fs.edit` (with `write=true`, `KB_ENABLE_WRITES=1`), `execute` Code Mode,
  `git.prepare_commit`/`git.receipt`/`git.sync` (commit explicit paths to main,
  push to origin), `comms` read-only search over the owner's message archives,
  and jobs/research reporting.
- **Existing automation pattern:** launchd jobs
  `xyz.umgbhalla.kb-comms-{imessage,whatsapp,telegram,discord,x}` run
  `~/hub/kb-mcp/scripts/comms_refresh.py` / `discord_refresh.py` on 120–1800 s
  intervals. They refresh normalized **source captures** in the KB worktree;
  they do **not** automatically edit canonical knowledge pages.
- **Cautions:** remote `kb-mcp` worktree has local edits (`README.md`,
  `scripts/comms_refresh.py`) from ongoing work; leave untouched unless
  coordinating. `KB_ENABLE_WRITES=1` means any authenticated `kb:read` session
  can edit/commit, so automation must be narrow (source/inbox paths only).

## 2. Data flow and ownership boundary

```text
Pendant (audio/Opus sealed, stars, optional IMU context)
   │ USB / BLE / Wi-Fi
   ▼
Mac host vault (owner key, raw audio outside Git, local Whisper transcript)
   │ feed packet: Markdown + manifest.json + hashes (ssh/rsync)
   ▼
Beam KB feeder (launchd `xyz.umgbhalla.pendant-feed`, modeled on kb-comms)
   │ writes ONLY:
   │   • sources/pendant/<YYYY>/<session>-<seq>.md
   │   • dated inbox/inbox.md pointer when meaningful/unclear
   │   • .workflow/pendant-feed/ receipt/manifest
   ▼
kb-mcp (auto-indexed Markdown) → kb.find/locate/search/read
   │
   └─ reviewed synthesis pass → canonical people/projects/devices/timeline pages
      (explicit search-before-write, citations, selective commit, git.sync)
```

- Raw audio **never** enters Git by default; it stays in the Mac vault. The KB
  note records hashes and a vault path; only explicitly chosen starred clips
  may be added later as KB attachments/LFS if the owner wants.
- Automated writes are limited to source captures and inbox pointers. Canonical
  knowledge changes require a reviewed pass following KB `AGENTS.md`.

## 3. Proposed `sources/pendant/` source convention

Directory: `sources/pendant/README.md` (scope/format) and
`sources/pendant/<YYYY>/<session>-<seq>.md` (one file per moment/recording).
No such convention exists in the KB yet.

Frontmatter example (fields to confirm with owner):

```yaml
---
type: pendant-recording
device_id: pending-owned-unit-1
session: 2
seq: 5038
captured_at: 2026-12-19T14:00:00+05:30   # only when host anchor known
duration_ms: 1800000
star_markers: [12000, 340000]
sha256_sealed: "<hex>"
sha256_audio: "<hex>"
audio_ref: "vault:device-<id>/audio/2026-12-19/session2-seq5038.ogg"
transcript: auto
transcript_model: "local-whisper-<model>"
updated: 2026-12-19
---
```

Body: short provenance header (device, capture scope, duration, stars, method
limits), transcript in a fenced `text` block with approximate timestamps, and
links to related operations only when known. Layer:
- transcript is **automatic, not human-verified**; mark uncertain/inaudible text;
- no private third-party details pasted into unrelated pages;
- inline audio path is a pointer to the private vault, never a Git blob;
- optional `src-` record under `sources/records/` once a moment is used as
  cited evidence in a canonical page.

Dated inbox pointer: add one bullet to `inbox/inbox.md` (or a dated inbox
note) naming the new source page and potential destination — do not create a
new project for every recording.

## 4. Feed mechanism options

**Recommended:** beam-side launchd feeder (`[PLAN]`):
- Mac vault writes packets into a drop dir on Beam (ssh/rsync), e.g.
  `~/.local/share/kb-mcp/pendant/inbox/`.
- `xyz.umgbhalla.pendant-feed` (Python, modeled on `comms_refresh.py`) validates
  packet schema/hashes, writes `sources/pendant/...` + inbox pointer idempotently,
  records a `.workflow/pendant-feed/` receipt, and commits only those exact
  paths (or leaves them for a reviewed commit if the worktree is dirty).
- Triggered either by launchd interval or by Mac invoking `ssh beam` command /
  kb-mcp API with a scoped API key. No cloud dependency.

Alternative (simpler M1): Mac calls `kb-mcp` HTTPS/API with an API key and uses
`fs.edit`/`execute` to create source page and commit — good for a single proof,
less convenient for binary packet files and offline retries. Either way, the
KB worktree must not be bulk-staged and credentials stay out of logs.

## 5. Recall / synthesis loop

- **Search/recall:** `kb.find` / `kb.locate` / `kb.search` cover Markdown source
  pages; `comms` remains available for message-archive cross-reference; `kb.related`
  / `kb.links` connect source notes to canonical pages.
- **Daily digest / synthesis (`[PLAN]`, reviewed):** search existing canonical
  homes before writing, read consequential source pages, update one canonical
  home plus linked summaries; use inbox for unclear items; cite source path/IDs;
  commit selected paths and `git.sync()`. No automatic fact assertion from
  unreviewed transcripts.

## 6. Build order

- **M1 (prototype):** manually export one local memo → transcript + feed packet
  → write `sources/pendant/...` on Beam → verify `kb-mcp` reads/searches it;
  no canonical edits.
- **M2:** add beam feeder launchd job + receipts + idempotent retry and commit
  only `sources/pendant/` + inbox pointer; document operator commands.
- **M3:** reviewed synthesis/digest + recall workflow; optional audio clip
  attachment policy and `kb-mcp` prompt/recipe documentation.
