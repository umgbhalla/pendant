# nRF5340 secure-boot key chain: where the verification keys live, and what can be rewritten in the field

Scope: public documentation only (NCS docs and source, MCUboot docs and source). No device, no dumps. Written 2026-12-17.
Doc basis: NCS `main` docs/source (page footer shows "3.4.99") and NCS v2.9.0 source. The Pendant's actual NCS version, and whether it uses NSIB at all, is **not in public docs** (needs device or community source).

## Bottom line

To boot owner-signed firmware, what must change depends on which bootloader the Pendant ships:

| Pendant boot chain | What holds the trust anchor | Rewritable in the field (no debugger)? | What you must rewrite |
|---|---|---|---|
| NSIB (b0) first stage, MCUboot or app behind it | Hashes of allowed ECDSA-P256 public keys, in the "provision" data (UICR OTP by default on nRF5340 per docs; or a flash partition if the build statically places it) | **No.** b0 and its provision data are fprotect-locked every boot, and OTP half-words are write-once. No public update path replaces b0. | Nothing you can change remotely. You need a signature from a key whose hash is already provisioned, or a full chip erase via debug access to wipe b0 and its provisioning, then reprogram. |
| MCUboot only (no b0) | Public key(s) compiled into the MCUboot binary (`keys.c` / `autogen-pubkey.c`) | Only if MCUboot is itself replaceable. A lone MCUboot is the immutable stage, so no. | Rebuild MCUboot with your public key and reflash it (debugger or whatever can write MCUboot's flash). |
| NSIB (b0) then upgradable MCUboot (s0/s1) | b0 verifies MCUboot using b0's provisioned key hashes. MCUboot verifies the app using the key compiled into MCUboot. | MCUboot can be field-updated only by an image that b0 accepts, so it needs a signature from the manufacturer's b0 key. | To change the app key you must replace MCUboot, which needs a b0-accepted signature. To change the b0 key set you must erase everything via debugger. |

Definitive answer for the b0 case: the b0 key-hash storage is **not** rewritable without a debugger/erase-all, and it is in one-time (OTP) storage by the NSIB docs' account for nRF5340. Whether the Pendant even uses NSIB is unknown from public docs.

## 1. nRF5340 chain: how b0 verifies, and where its key lives

- Algorithm: NSIB supports only ECDSA-P256. MCUboot supports RSA-2048, RSA-3072, ECDSA-P256, ED25519.
  - https://nrfconnectdocs.nordicsemi.com/ncs/latest/nrf/app_dev/bootloaders_dfu/mcuboot_nsib/bootloader_signature_keys.html
  - source: https://raw.githubusercontent.com/nrfconnect/sdk-nrf/main/doc/nrf/app_dev/bootloaders_dfu/mcuboot_nsib/bootloader_signature_keys.rst
- What b0 stores: **hashes of the public keys, not the keys**. The next image carries the full public key in its metadata. b0 hashes it and compares to the provisioned hashes. Quote: "NSIB only stores the hashes of the provisioned keys and compares only the hashes of these keys. The next image has metadata containing the full public key..." Matching hash at index N invalidates all lower-index hashes permanently.
  - https://nrfconnectdocs.nordicsemi.com/ncs/latest/nrf/samples/bootloader/README.html
  - source: https://raw.githubusercontent.com/nrfconnect/sdk-nrf/main/samples/bootloader/README.rst
- Not compiled in: "The public key hashes are not compiled with the source code of the NSIB. Instead, they must be written to the device in a process called *provisioning*." By default the hashes are merged into the b0 HEX and programmed together; manufacturing can program them separately (`scripts/bootloader/provision.py`).
  - same README as above. Build side: https://raw.githubusercontent.com/nrfconnect/sdk-nrf/main/cmake/sysbuild/provision_hex.cmake
- Where it lives (documented):
  - Docs say on nRF91 and nRF5340 the provisioned data is held in the **OTP region of the UICR** "instead of the internal flash memory". The bl_storage library page repeats this: "The library uses either the OTP region of the user information configuration registers (UICR), when present on nRF91 Series or nRF5340 devices, or the internal flash memory."
    - https://nrfconnectdocs.nordicsemi.com/ncs/latest/nrf/libraries/security/bootloader/bl_storage.html
    - source: https://raw.githubusercontent.com/nrfconnect/sdk-nrf/main/doc/nrf/libraries/security/bootloader/bl_storage.rst
  - Devicetree labels (NCS main): `b0_partition` (b0 image), `bl_storage` and `provision_partition` (provisioning data), `s0_partition`/`s1_partition` (next stage). "When provisioning data is stored in the OTP region, it will not appear in the internal flash layout."
  - Data layout (`struct bl_storage_data`): lifecycle state, 32-byte implementation ID, `s0_address`, `s1_address`, `num_public_keys`, then `key_data[]` entries of {valid, hash[], optional revoked}, then monotonic counters and variable data. `MAX_NUM_PUBLIC_KEYS` is 16 in v2.9.0 source. Invalidation tokens are written as `0xFFFF0000` over `0x50FAFFFF`.
    - https://raw.githubusercontent.com/nrfconnect/sdk-nrf/main/include/bl_storage.h
    - https://raw.githubusercontent.com/nrfconnect/sdk-nrf/v2.9.0/subsys/bootloader/bl_storage/bl_storage.c
  - Flash-partition variant exists in practice: the nRF Desktop nRF5340 DK configuration places provisioning in an internal-flash partition (`provision` at 0x8000, size 0x1000, directly after a 0x8000-byte b0 at 0x0, inside `b0_container`), and its overlay comment says "B0 reads provisioning data from internal flash on nRF5340". So a given product's layout is a build choice. The bl_storage.c source comment also says storage is "usually, but not always, in UICR".
    - https://raw.githubusercontent.com/nrfconnect/sdk-nrf/main/applications/nrf_desktop/configuration/nrf5340dk_nrf5340_cpuapp/memory_map_b0.dtsi
    - https://raw.githubusercontent.com/nrfconnect/sdk-nrf/v2.9.0/applications/nrf_desktop/configuration/nrf5340dk_nrf5340_cpuapp/pm_static.yml
  - Addresses: public docs I fetched give UICR base for nRF5340 app core as 0x00FF8000 (`uicr@ff8000` in the Zephyr dtsi) and net core 0x01FF8000. A search-result summary of third-party datasheets puts UICR OTP at 0x00FF8100, 768 bytes (192 words); that is from secondary sources, not the Nordic product spec, which I could not fetch. The exact offset where b0's `bl_storage` struct starts inside OTP is **not in the docs I could retrieve**: needs the product spec or the board's resolved devicetree/hex.
    - https://raw.githubusercontent.com/nrfconnect/sdk-zephyr/main/dts/arm/nordic/nrf5340_cpuapp.dtsi
    - https://raw.githubusercontent.com/nrfconnect/sdk-zephyr/main/dts/arm/nordic/nrf5340_cpunet.dtsi
    - https://kb.segger.com/Nordic_Semiconductor_nRF5340 (secondary)

## 2. Is that storage protected after provisioning?

- OTP form: "The one-time programmable (OTP) region is a special region of the UICR that only allows flash memory writes in half-word lengths, and *only* when the target half-word has the value of 0xFFFF." "Provisioned data cannot be written more than once to the target device." A key hash containing a `0xFFFF` half-word is rejected (b0 refuses to boot) because it could not be made immutable. "On the nRF91 Series and nRF5340 devices, the UICR can only be erased by erasing the entire flash memory."
  - https://nrfconnectdocs.nordicsemi.com/ncs/latest/nrf/samples/bootloader/README.html (section "OTP regions")
- So, in the OTP case, a field write cannot alter written half-words. Only a whole-chip erase (which also wipes b0 and the app) resets UICR, and that needs debug-port access (nrfjprog/nrfutil eraseall via the CTRL-AP), which is the thing you said you do not have. Whether the Pendant has ERASEPROTECT/APPROTECT set (which could block even that) is **not determinable from public docs** (needs device or community source); I did not retrieve the product-spec registers.
- Flash form: b0 locks its own region every boot. "the immutable bootloader locks the flash memory address range containing itself and its configuration using the hardware available... (The immutable bootloader cannot be modified or deleted without erasing the entire device.)" The fprotect driver uses ACL, BPROT, RRAMC or SPU depending on chip, "irreversible until a reset occurs"; b0 re-applies it each boot before jumping. The bl_storage page says that when internal flash is used, "the bootloader blocks the write access before booting the next image."
  - https://nrfconnectdocs.nordicsemi.com/ncs/latest/nrf/app_dev/bootloaders_dfu/mcuboot_nsib/bootloader.html
  - https://nrfconnectdocs.nordicsemi.com/ncs/latest/nrf/libraries/security/bootloader/fprotect.html
  - source: https://raw.githubusercontent.com/nrfconnect/sdk-nrf/main/doc/nrf/app_dev/bootloaders_dfu/mcuboot_nsib/bootloader.rst
- Field "revocation" is only a one-way shrink of the allowed list: "These keys are kept internally by the bootloader, so the list of available public keys cannot change once it is deployed." You can invalidate earlier keys by shipping an image signed by a later key already in the list; you cannot add keys.
  - https://nrfconnectdocs.nordicsemi.com/ncs/latest/nrf/app_dev/bootloaders_dfu/mcuboot_nsib/bootloader_signature_keys.html
- NSIB itself cannot do SMP/BLE DFU; app updates over BLE need MCUboot as second stage (doc note on the NSIB sample page).

## 3. b0n (network-core bootloader) keys

- b0n (the "network core bootloader" sample, `samples/nrf5340/netboot`) does **no signature check of its own by default**. MCUboot on the app core verifies a new net-core image and hands b0n an update instruction plus the image's SHA and data via shared SRAM (PCD). b0n copies it, compares the SHA, reports the result, then locks itself and the net-core app with the ACL peripheral.
  - https://nrfconnectdocs.nordicsemi.com/ncs/latest/nrf/samples/nrf5340/netboot/README.html
  - source: https://raw.githubusercontent.com/nrfconnect/sdk-nrf/main/samples/nrf5340/netboot/README.rst
- Sysbuild Kconfig: for `SECURE_BOOT_NETCORE`, the default signature mode is "Unused" ("network core signature checking support is disabled by default selection to reduce flash usage"), hash mode defaults to Software. "Application core verifies image".
  - https://raw.githubusercontent.com/nrfconnect/sdk-nrf/main/sysbuild/Kconfig.secureboot
- So for the net core the effective trust anchor is MCUboot's key on the app core (section 4), plus b0n's own flash lock. Where a b0n key hash would live if signature mode were switched on: it uses the same bl_storage library and a `provision` partition in `b0n_container` (`b0n_container: span: [b0n, provision]`, v2.9.0 `samples/nrf5340/netboot/pm.yml`), i.e. the net core's own flash/UICR. The exact addresses on a given Pendant are **not in public docs**.
  - https://raw.githubusercontent.com/nrfconnect/sdk-nrf/v2.9.0/samples/nrf5340/netboot/pm.yml

## 4. MCUboot on NCS: is the public key compiled in?

- Yes. MCUboot embeds the public key in its own image. The build extracts it with `imgtool getpub` from the file named by `CONFIG_BOOT_SIGNATURE_KEY_FILE` (a keypair or public-only PEM; comma-separated list allowed) into `autogen-pubkey.c`, compiled into `boot/zephyr/keys.c`. MCUboot docs: "It is necessary to extract the public key and insert it into the bootloader." There is no separate provisioned key store in stock MCUboot on nRF5340 (the KMU key storage that the NCS docs mention is for nRF54L).
  - https://raw.githubusercontent.com/mcu-tools/mcuboot/main/docs/readme-zephyr.md
  - https://raw.githubusercontent.com/mcu-tools/mcuboot/main/docs/signed_images.md
  - https://raw.githubusercontent.com/mcu-tools/mcuboot/main/boot/zephyr/CMakeLists.txt
- Replacing the MCUboot key therefore means rebuilding and reflashing MCUboot.
- NCS default MCUboot key is a public dev key in the MCUboot repo; NCS warns never to ship with it. This matters only for checking whether a unit might be using it (unknown; needs device).
  - https://nrfconnectdocs.nordicsemi.com/ncs/latest/nrf/app_dev/bootloaders_dfu/mcuboot_nsib/bootloader_signature_keys.html
- With NSIB + MCUboot, MCUboot lives in s0/s1 and is updated like an app image, but b0 must verify it, so the b0 key governs MCUboot updates ("The immutable bootloader, acting as the root of trust, protects the upgradable bootloader").
  - https://nrfconnectdocs.nordicsemi.com/ncs/latest/nrf/app_dev/bootloaders_dfu/mcuboot_nsib/bootloader.html

## What "owner-signed firmware" requires, by case

1. Identify the chain (needs device/community data, not public docs): is b0 present, is provision data in UICR OTP or a flash partition, how many key hashes are provisioned, is MCUboot the second stage, and which signing key MCUboot embeds.
2. If b0 is present: b0's hash list (OTP or locked flash) cannot be rewritten without debug-port erase-all. Without that, only a firmware signed by an already-provisioned key's private half will boot. Owner keys cannot be added.
3. If only MCUboot: replace MCUboot (rebuilt with your public key). Possible only through the debug port, or a vendor-signed update that carries your MCUboot (not realistic).
4. Net core: MCUboot-on-app-core is the verifier; b0n checks only a SHA by default.
5. Anything in OTP (UICR OTP half-words) is one-time. A no-debugger field write cannot change it.

## Not answered by public docs (needs non-public or community source)

- The Pendant's actual chain, NCS version, key count, partition addresses.
- The exact UICR OTP offset of b0's provision data on nRF5340 (docs give structure, not the nRF5340 offset). Nordic product specification pages (UICR, ERASEPROTECT, APPROTECT, CTRL-AP) at docs.nordicsemi.com were not retrievable here; DevZone threads on UICR OTP behaviour exist but were not read.
- Whether ERASEPROTECT/APPROTECT is set on shipped units.
