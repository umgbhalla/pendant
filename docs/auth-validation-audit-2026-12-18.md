# Stock MCUboot authentication / signature / keyhash / TLV audit

Date: 2026-12-18. Scope: offline static + host-source audit of the stock app-core
loader `/tmp/stock_loader.bin` / `dumps/flash/app_00000000-00100000.bin`
`0x00000–0x13FFF` (sha256 `bd35f61d3be2e89d49d2c438603065d17854bb869c4f19262f3448c00e4c0e5a`)
against exact-generation `/tmp/mcuboot-2.0.99-ncs1` (`nrfconnect/sdk-mcuboot@v2.0.99-ncs1`).
No device interaction, no flashing, no cloud.

## Verdict

**No authentication bypass found. For the app-core image 0 boot path, stock
validation is fail-closed against every tested logical variant: unsigned images,
missing/duplicate/misordered TLVs, keyhash-length/prefix abuse, malformed DER,
zero-length/oversized TLVs, protected/unprotected section confusion, TLV-end
boundaries, malformed header arithmetic, and unsigned overwrite/dependency copy
paths are all rejected before the jump (or their copied unsigned image is rejected
by mandatory post-copy primary revalidation).**

There are several real *logic/hardening defects* (zero/prefix-length KEYHASH
accepted, lax DER parsing, TLV payloads allowed past `tlv_end`, header-size sanity
checked only after `bootutil_img_validate`, FIH profile off). None yields ECDSA
forgery or a jump to unvalidated bytes under software-only assumptions, because
every route still requires a valid ECDSA-P256 signature over the computed SHA-256
digest with the embedded vendor key, and the boot target is always the cached
primary-slot header after mandatory primary validation.

Static confidence: **very high** for the instruction/source match and validation
control flow. Dynamic confidence: **high** for the tested exact-source matrix (real
TinyCrypt + mbedTLS ASN.1); tests were host-source, not a stock-Renode boot of each
crafted image, but the stock disassembly matches each relevant branch.

## Exact stock validation chain (Thumb PCs, bit 0 clear)

| Step | Address / source | Logic |
|---|---|---|
| `main` boot decision | `0x666` call `boot_go` (`0x1490`); `0x66a–0x670` compare return to `FIH_SUCCESS` at `0x200027a0`; non-success → `0x674` error + serial recovery/hang | Only `boot_go` success reaches lock/jump. |
| `boot_go` | `0x1490`: clears 188-byte `boot_data` at `0x20004ba4` (literal `0x14ac`), calls `context_boot_go` `0xd64` | Clears cached headers, `img_mask[2]`, swap types. `img_mask[0]` remains 0. |
| swap type / secondary gate | `context_boot_go` `0xf5a` → `boot_swap_type_multi` `0x7d64`; `0xf5e` tests upgrade types `{2,3,4}`; `0xf6a` calls `boot_validate_slot(secondary)` `0xaf4`; `0xf6e–0xf80` only accepts exact `FIH_SUCCESS` (`0x200027a0` = 0) as `upgrade_valid`; else maps `FIH_NO_BOOTABLE_IMAGE` to NONE / other to FAIL | Any copy/update requires secondary primary-validation first; no upgrade without valid secondary. |
| `boot_validate_slot` | `0xaf4`: opens slot area `0x2310`; erased-header / `IMAGE_F_NON_BOOTABLE` reject `0xb16–0xb38`; downgrade check `0xb4a–0xb7e` (image1 secondary calls `pcd_version_cmp_net` `0x7b00` *before* signature validation, a side-effect-only pre-auth call); hook call `0xb9c` → `0x7b88`; compare hook result to `FIH_BOOT_HOOK_REGULAR` at `0xba2–0xba8`; if regular call `bootutil_img_validate` `0xbd0`; post-check `boot_is_header_valid` + exact `FIH_SUCCESS` at `0xbd6–0xc02` | Invalid primary/secondary returns `FIH_NO_BOOTABLE_IMAGE` (`0x200020b4`); never returns success unless both header sanity and crypto validation succeed (except hook-skipped image1 primary, not booted). |
| `bootutil_img_validate` | `0x77c`; hash SHA-256 of flash `[0, ih_hdr_size+ih_img_size+ih_protect_tlv_size)` at `0x7b0–0x876` (size fields from cached header; data re-read from `fap` at `0x862` `flash_area_read` `0xcec8`); TLV begin `0x7e6` → `0xb420`; `tlv_end > bootutil_max_image_size(fap)` reject `0x7f0–0x7f8` → `0xb5d0` → `0xdac8` = `(fa_size-0x18)&~7 - 0x10` (= `fa_size-0x28`); TLV loop `0x80c` `0xb4bc` | Hash computed before TLV parse; size arithmetic matches source lines `113–118`. |
| SHA-256 TLV | type `0x10`: `0x818–0x826` type/len==32; read 32 bytes; memcmp computed hash vs TLV `0x836–0x83e`; compare against `FIH_SUCCESS` at `0x840–0x846`; sets `image_hash_valid=1` at `0x878` | Missing/wrong-length/wrong-value/mismatch all fail. Duplicate TLVs all checked (a bad one fails). |
| KEYHASH TLV | type `0x01`: `0x87e–0x8e4`; len ≤32 (`0x882`); read; loop over key count at `0x10790` (=1), SHA-256 of key blob, `memcmp(hash, keyhash, keyhash_len)` at `0x8da`; match yields key_id index in `r7` | `keyhash_len==0` trivially matches key 0 (`memcmp(...,0)==0`); prefix lengths 1..31 match only if prefix equals key hash. No key injection: static one-key table at `0x10794` → key `0x1125f` (91-byte DER, sha256 `95126e31…b4634`) and len ptr `0x10798`→`0x1095c` (=91). `MCUBOOT_HW_KEY` off (no PUBKEY TLV branch). |
| ECDSA TLV | type `0x22`: `0x8e6–0x920`; key_id must be valid (`0x8ea–0x8f4`, otherwise skip); len ≤128 (`0x8f6–0x8fc`); read; call `bootutil_verify_sig` `0x940` at `0x91a`; result overwrites `r5`; key_id reset to -1; end `0x922–0x92c` requires `image_hash_valid!=0` and returns `r5` (initial `FIH_FAILURE` at `[0x200020b8]` = -1) | No hash TLV but valid sig fails; valid hash with no sig returns -1; every processed sig must be valid (last result wins); sig TLV before keyhash is skipped. |
| `bootutil_verify_sig` | `0x940–0xa46`: loads key id from stack (`0x94a`), parses DER pubkey with mbedTLS ASN.1 helpers `0xb7bc/0xb80c/0xb7e4`, checks OID lengths/data, parses seq `0x9d8`, reads r/s via `0xb554` at `0x9ee`/`0x9fa`, checks `pk[0]==0x04` `0xa00`, calls `uECC_secp256r1` `0x16f0` at `0xa14`, calls `uECC_verify` `0xc184` at `0xa24`, **requires return == 1** at `0xa28`, loads `FIH_SUCCESS` `[0x200027a0]` only on success; all failure paths load `[0x200020b8]` = -1 | Key blob fixed; r/s zero/≥n rejected by TinyCrypt `uECC_verify`; no fault/return-code laxity. |
| `bootutil_tlv_iter_begin` / `next` | begin `0xb420–0xb4b4`: `off_=ih_hdr_size+ih_img_size`; reads info at `off_` (4 B); if magic `0x6908` requires `ih_protect_tlv_size==info.it_tlv_tot`, reads second info at `off_+prot`; else requires `ih_protect_tlv_size==0`; second magic must be `0x6907`; sets `prot_end=off_+prot`, `tlv_end=off_+prot+second.tot`, `tlv_off=off_+4`. next `0xb4bc–0xb552`: loop while `tlv_off<tlv_end`, skip 4 at exact `prot_end`, read 4-byte TLV header, for `prot` stop if `tlv_off>=prot_end`, return matching type or advance `4+it_len`. | Matches source `tlv.c:39–134`. Does **not** validate TLV payload/header fits inside `tlv_end` (see defects). |
| FIH config | No CFI/delay calls in validation path; direct comparisons against globals `0x200020b0` (=1 hook-regular), `0x200020b4` (=1 no-bootable), `0x200020b8` (=-1 failure), `0x200027a0` (=0 success, zeroed `.bss`) | `MCUBOOT_FIH_PROFILE_OFF` behavior; not a software auth bypass, but no FI hardening. |

Stock source offsets for the same chain: `image_validate.c:113–118` (hash size),
`:374–382` (`tlv_end` check), `:396–468` (TLV checks), `:510–529` (final
hash/sig requirement), `:206–239` (`bootutil_find_key`), `loader.c:745–834`
(`boot_validate_slot`), `:583–600` (`boot_is_header_valid`), `:1045–1138`
(secondary validation before update), `:2408–2416` (update switch),
`:2446–2504` (final primary reload+revalidation), `tlv.c:39–134`,
`ecdsa.h:95–191` (pubkey/sig DER helpers).

## Ranked findings / negative verdicts

1. **NO BYPASS — unsigned/mutated image, missing/zeroed signature, or attacker
   self-computed SHA-256 TLV (confidence: very high).**
   `valid_signature`/`r5` initializes to `FIH_FAILURE` and only becomes success
   from `uECC_verify(...)==1` with the fixed vendor key (`0x940`/`0xa28`); missing
   SHA-256 TLV leaves `image_hash_valid=0` and forces failure at `0x922`/`0x510`.
   Host tests: `seed_missing_sig`, `seed_hash_only_no_sig`,
   `seed_missing_hash`, `seed_sig_only_no_hash`, `seed_keyhash0_hash_no_sig`,
   `seed_hash_for_modified_payload_no_sig`, `seed_payload_modified` all `ret=-1`.
   Required crafted bytes: changing any authenticated byte changes the SHA-256
   digest; forging ECDSA-P256 under the vendor key is infeasible.

2. **NO BYPASS — KEYHASH logic defect (confidence: high; severity low with one
   key).** `bootutil_find_key` (`image_validate.c:207–229`, stock `0x87e–0x8e4`)
   accepts `IMAGE_TLV_KEYHASH` length 0 (memcmp length 0 returns 0) and any
   1..31-byte prefix matching the real key hash; wrong 32-byte or >32-byte
   reject. Tests: `seed_keyhash_len0`, `seed_keyhash_len1_prefix`,
   `seed_keyhash_len31_prefix` return success *when supplied with the genuine
   valid signature*; `seed_missing_keyhash` (sig after no keyhash),
   `seed_keyhash_len32_len33`, `seed_keyhash_wrong32` return failure. Impact:
   selects embedded `bootutil_keys[0]`; with stock `bootutil_key_cnt=1` this is
   the only key anyway. Multiple-key builds would lose strict key-id binding.
   Next test only if firmware revision has >1 embedded key.

3. **NO BYPASS — DER parser laxness / signature malleability (confidence: high).**
   `bootutil_decode_sig` (`ecdsa.h:162–191`, stock `0x9cc–0x9fe`) parses r/s to
   the TLV end, does not require the sequence length to match consumed bytes, and
   accepts trailing bytes; `bootutil_read_bigint` (`ecdsa.h:152–160`, stock
   `0xb554–0xb5aa`) accepts integer length >32 by dropping high bytes and does not
   enforce minimal/positive encoding. Tests: `seed_sig_der_trailing`,
   `seed_sig_der_seqlen_short`, `seed_sig_der_r_leading0` return success with the
   same valid signature; `seed_sig_der_seqlen_long` (overrun), `seed_sig_len0`,
   `seed_sig_len129`, `seed_sig_garbage`, `seed_sig_der_zeros` (r=s=0) fail.
   The decoded r/s still must satisfy TinyCrypt ECDSA verification against fixed
   pubkey and computed digest (`0xa24–0xa2a` checks return ==1). No forgery from
   encoding aliases. Next test: none for auth; strict-canonicality only matters if
   an app relies on signature-byte uniqueness.

4. **NO BYPASS — TLV iterator boundary laxity / missing protected-vs-unprotected
   allow-list (confidence: high).** `tlv.c:105–130` (stock `0xb4e4–0xb552`)
   advances `tlv_off` by `4+it_len` without checking `tlv_off+4+it_len <=
   tlv_end` or `off+len <= tlv_end`; it checks only starting offset and outer
   `tlv_end <= max_image_size`. Test `seed_info_tot_sig_hdr_plus1` (declared
   TLV total ends 1 byte into signature TLV header; signature payload lies past
   `tlv_end`) still validates because parser reads full 4-byte header at
   `tlv_off<tlv_end` then reads `len` bytes from flash. `seed_info_tot_0xffff`
   accepts trailing erased FF as unknown TLVs; `seed_info_tot_hash_sig_omitted`
   fails because expected TLVs are never visited. Protected/unprotected checks:
   `custom_prot_valid` passes; `custom_prot_tamper`,
   `custom_prot_hdr_size_mismatch`, `custom_prot_hdr_nonzero_info_normal`,
   `custom_second_info_bad_magic`, `custom_first_magic_prot_no_hdr` fail.
   Restricting which TLV types may live in unprotected/protected regions would be
   defense-in-depth; the stock validator still compares the computed SHA-256 and
   verifies ECDSA over it for any TLV placement. Next test: none for auth bypass;
   allow-list regression not present in this stock version (#3046 is newer).

5. **NO BYPASS — header arithmetic wrap (`image_validate` alone accepts, boot
   path rejects) (confidence: very high).** `bootutil_img_hash` computes
   `ih_hdr_size + ih_img_size + ih_protect_tlv_size` in `uint32_t`; `BOOT_TLV_OFF`
   also wraps. Test `custom_hdr_wrap_signed_validator_only` (hdr_size `0x200`,
   img_size `0xFFFFFFFF`, signed by test key over wrapped 0x1FF-byte hash region)
   returns `ret=0` from `bootutil_img_validate` with `hdr_valid=0`; in the real
   boot path `boot_is_header_valid` (`loader.c:583–600`, stock `0xbd6–0xbfa`)
   rejects overflow/`sum >= fa_size` after `bootutil_img_validate` and returns
   failure (`0xbd6–0xc04`, `0x821–0x834`). An attacker cannot forge the vendor
   signature needed for this variant. Callers `bs_list`/`bs_set` validate without
   the post-header check, but only report/query/set trailer state; boot still
   enforces `boot_validate_slot`. Confidence note: if a future path trusted a
   `bs_list` success as boot authorization this would matter.

6. **NO BYPASS — duplicate/ordering/key-length tests (confidence: high).**
   - duplicate SHA-256: one good + one bad always fails (`seed_dup_hash_good_bad`,
     `seed_dup_hash_bad_good` both `ret=-1`).
   - duplicate ECDSA: good+bad fails, bad+good passes
     (`seed_dup_sig_good_bad` `-1`, `seed_dup_sig_bad_good` `0`).
   - sig before keyhash skipped → fail (`seed_sig_before_keyhash` `-1`);
     keyhash,sig,hash order succeeds (`seed_order_sig_hash` `0`).
   - SHA-384 type `0x11` ignored as wrong expected hash type
     (`seed_hash_type_sha384` `-1`); hash len31/33 fail.
   - `seed_unknown_tlv`, `seed_extraneous_after_tlv` succeed but unknown TLVs/
     trailing bytes are never executed and cannot alter ECDSA verdict.
   - `large_tlv_end_eq_max` (`tlv_end == fa_size-0x28`) passes;
     `large_tlv_end_max_plus1` and `large_tlv_end_over_max` fail at `0x7f0–0x7f8`.
   - `seed_info_tot_0xffff` etc. are parser-resilience only.

7. **NO BYPASS — image1 primary hook skip is unreachable for boot (confidence:
   very high).** Stock hooks: `boot_read_image_header_hook` `0xda10` writes a
   synthetic fixed header for `(img_index==1, slot==0)` and returns 0;
   `boot_image_check_hook` `0x7b88` returns `FIH_SUCCESS` (`[0x200027a0]`) only
   for `(img_index==1 && slot==0)`, otherwise `FIH_BOOT_HOOK_REGULAR`
   (`0x200020b0`). Thus net-core/image1 primary skips crypto validation. However
   `main` calls `boot_go` (not `boot_go_for_image_id`), `boot_go` clears
   `boot_data` including `img_mask`, `fill_rsp` (`0x145a–0x1482`) unconditionally
   picks image 0 because `img_mask[0]==0`, and sets `rsp->br_image_off` from area
   5 `fa_off=0x14000` plus `br_hdr=&boot_data.imgs[0][0].hdr`. Image1 primary is
   never selected as the app jump target on stock boot. (Its synthetic header
   fields are fixed constants written by the hook, not attacker bytes.)

8. **NO BYPASS via jump target / TOCTOU / overwrite-copy / dependency path
   (confidence: very high for static path; dynamic concurrency excluded).**
   - `do_boot` (`main.c:226–250`, stock main `0x6ae–0x6ec`): after
     `fprotect_area(0,0x14000)` at `0x698` and `pcd_lock_ram` at `0x6aa`, calls
     `flash_device_base(br_flash_dev_id=0)` (`0x724`, only accepts 0), computes
     `vt = br_image_off (0x14000) + br_hdr->ih_hdr_size` (`0x6b8–0x6c6`), loads
     MSP from `[vt+0]` (`0x6d8`) and reset from `[vt+4]` (`0x6ea`), `blx` at
     `0x6ec`. `br_image_off` is fixed area 5 offset `0x14000`; `ih_hdr_size`
     comes from the cached header `boot_data.imgs[0][0].hdr` that was validated
     (hash covers header bytes and `boot_is_header_valid` bounds sum < `0xEC000`,
     so target stays within app slot). No validation coverage gap for a
     vendor-signed image.
   - Header/TLV region is writable pre-lock by the app/serial upload, but normal
     boot is single-threaded: headers are read into `boot_data` in
     `boot_prepare_image_for_update`/`boot_read_image_headers`, validated against
     flash bytes via `bootutil_img_validate`, then jumped using the same cached
     header. Serial recovery is entered before `boot_go` and does not return.
   - Overwrite-only update copy (`context_boot_go` inlined `boot_copy_image`
     `0x1170–0x12e0`) only runs after `boot_validated_swap_type` validated the
     secondary (`0xf6a`) and after dependency checks; it copies secondary→primary
     using `boot_read_image_size` (TLV `0x6908`/`0x6907` checks at
     `0x12fa–0x1362`), writes trailer magic (`0x126a`), then `context_boot_go`
     reloads headers and **re-validates primary** at `0x13fc` (`loader.c:2463–2504`).
     Even a copy triggered from a malformed dependency result cannot jump before
     that revalidation; unsigned copied bytes cause failure.
   - Dependency pre-validation gap (`loader.c:1643–1683`, `1760–1797`): with
     `has_upgrade` true from another image, a `NONE`-swap image parses protected
     dependency TLVs from its primary header before primary validation; an
     unsatisfied dependency can flip `NONE→REVERT`. That can force an overwrite
     copy of secondary→primary, but the copied image then hits the mandatory
     primary reload+validation at `0x13fc`; unsigned copy is rejected. DoS only.
   - Double-fetch/TOCTOU between validation reads and copy/execute would require
     a concurrent writer to the secondary NAND/SPI (live bus interposition) or
     RAM/flash modification after cache read; no software-only writer exists in
     normal boot (net core off; PCD image1 pre-auth side effect does not boot
     attacker net code pre-lock per prior B0N audit). Not reachable by crafted
     image bytes alone.

9. **FIH / assert observations (not software bypasses).** Stock has
   `MCUBOOT_FIH_PROFILE_OFF`: no CFI/delay, return values are plain 0/-1/1, global
   `FIH_SUCCESS`/`FIH_FAILURE` words live in writable RAM (`0x200020b0`,
   `0x200020b4`, `0x200020b8`, `0x200027a0`; `.bss` zeroing at reset covers
   `0x200027a0`). A separate RAM-write/glitch primitive could target these, but
   this audit found no image/TLV/auth path that writes them. `assert(rc == 0)`
   in copy paths being compiled out would only continue with `src_size=0`/failed
   copy and then fail primary revalidation; no acceptance path observed.

## Empirical test matrix (host exact-source harness)

Artifacts:
`build/fuzz-mcuboot/validate_audit/runner` (calls exact
`bootutil_img_validate` with real TinyCrypt SHA-256/ECDSA + mbedTLS ASN.1),
`validate_audit/matrix.py`, `validate_audit/matrix.log`,
`validate_audit/results.json`, generated cases under
`validate_audit/cases/`. Build script `validate_audit/build.sh`.

Seed: `build/fuzz-mcuboot/seed_image.bin` (test key DER hash
`534ce2bd…72fe`, image header 0x200, payload 256, TLV info `0x6907` with
keyhash `0x01`, SHA256 `0x10`, DER ECDSA `0x22`). Valid baseline returns
`valid_ret=0 (FIH_SUCCESS=0), hdr_valid=1`. 46 cases run; **all expected outcomes
matched (0 mismatches)**: 30 rejected (`ok=0,hdr_valid=1`), 15 accepted with a
valid boot-path header (`ok=1,hdr_valid=1` — valid baselines, protected-TLV valid
image, keyhash-prefix/DER-encoding aliases of the same genuine signature, TLV
boundary/trailing-garbage cases, hash/sig TLV ordering), and 1 accepted by
`bootutil_img_validate` only with `hdr_valid=0` (wrapped-size signed test image,
rejected by `boot_is_header_valid` in the real boot path). Full log at
`validate_audit/matrix.log`; per-case exact bytes under `validate_audit/cases/`.
