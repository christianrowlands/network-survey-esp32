# Firmware release manifest

Each firmware release publishes the OTA app images, one per supported board,
and a signed manifest that the app reads to offer updates (protocol.md
section 10). `scripts/sign-release.sh` produces all of it from the output of
`scripts/build-all-targets.sh`.

## Files

| File | Content |
|---|---|
| `firmware-manifest.json` | The manifest below. |
| `firmware-manifest.json.sig` | Ed25519 signature over the exact bytes of `firmware-manifest.json`, base64, one line. |
| `firmware-manifest.json.mldsa87.sig` | ML-DSA-87 signature over the exact bytes of `firmware-manifest.json`, manifest context, base64, one line. |
| `network-survey-board-<board>-<version>.bin` | ESP-IDF app image for OTA (not the merged flash image). |
| `network-survey-board-<board>-<version>.bin.sig` | Ed25519 signature over the image bytes, base64, one line. |
| `network-survey-board-<board>-<version>.bin.mldsa87.sig` | ML-DSA-87 signature over the image bytes, image context, base64, one line. |

The app downloads the manifest and its signature files from the same location
(the manifest URL with `.sig` and `.mldsa87.sig` appended).

## Signatures

Every signed file has two signatures, made with the two keys of one named key
pair: Ed25519, and ML-DSA-87 (FIPS 204), a post-quantum algorithm. For an
app that checks both, forging a release takes breaking both.

| Item | Value |
|---|---|
| Ed25519 | Plain Ed25519 over the file's bytes, no context. |
| ML-DSA-87 | Pure ML-DSA-87 (never the pre-hash HashML-DSA variant) over the file's bytes, with a context string. |
| ML-DSA-87 context | `ns-scout-firmware-manifest-v1` for the manifest, `ns-scout-firmware-image-v1` for an image (UTF-8 bytes). |
| Signature encoding | Standard base64 of the raw signature (64 bytes for Ed25519, 4627 for ML-DSA-87), one line ending in `\n`. |
| Public key encoding | Standard base64 of the raw key (32 bytes for Ed25519, 2592 for ML-DSA-87). In a `.pub` file, lines starting with `#` are comments and the base64 may wrap over several lines. |
| Key pairs | `release`, `backup` and `dev` (`scripts/keys/`). The apps trust the release and backup pairs; `dev` is for local testing and test fixtures only. |

A file is trusted only when both signatures verify under the same named pair.
An Ed25519 signature from one pair with an ML-DSA-87 signature from another
is refused. The manifest's ML-DSA-87 signature covers each image's `sha256`,
so it binds the images too; the manifest has no ML-DSA-87 field of its own
and its `format` stays 1.

App versions from before ML-DSA-87 signing check only the Ed25519
signatures, and so does the iPhone app on iOS versions below 26, which lack
ML-DSA-87. The Ed25519 files and the manifest's `signature` fields are
unchanged, so those apps keep working.

That exception depends only on the app build and the OS, never on what the
release host serves. An app that can check ML-DSA-87 treats a missing,
unreadable or invalid `.mldsa87.sig` as a failed check and refuses the
release; it never falls back to Ed25519 only. Otherwise an attacker on the
network path, or a hostile release host, could delete the file and downgrade
the app to Ed25519.

`test/fixtures/firmware-signing/` holds real `sign_release.py` output, signed
with the dev pair, for testing verifiers.

## Manifest

```json
{
  "format": 1,
  "name": "NS Scout firmware",
  "version": "0.2.0",
  "min_version": "0.1.0",
  "protocol_major": 1,
  "protocol_minor": 0,
  "released": "2026-10-22T12:00:00Z",
  "images": [
    {
      "board": "esp32c5-devkitc1",
      "board_model": "ESP32_C5_DEVKITC_1",
      "chip": "ESP32_C5",
      "file": "network-survey-board-esp32c5-devkitc1-0.2.0.bin",
      "url": "network-survey-board-esp32c5-devkitc1-0.2.0.bin",
      "size": 651360,
      "sha256": "71b6b464...",
      "signature": "B5G3u3rg..."
    }
  ]
}
```

| Field | Meaning |
|---|---|
| `format` | Manifest format, 1. An app ignores a manifest with a format it does not know. |
| `version` | Firmware version, semantic versioning (`PROJECT_VER`). |
| `min_version` | Oldest version still considered safe to install (`--min-version`, default `0.0.0`). Raise it when older releases must never be installed again, for example after a security fix. |
| `protocol_major`, `protocol_minor` | Board protocol version this firmware speaks. |
| `released` | UTC time the manifest was signed (`SOURCE_DATE_EPOCH` when set). |
| `images[].board` | Build name from `build-all-targets.sh`, for people. |
| `images[].board_model` | `BoardModel` enum name without the `BOARD_MODEL_` prefix, as the board reports it in `BoardInfo.board_model`. |
| `images[].chip` | `Chip` enum name without the `CHIP_` prefix, as in `BoardInfo.chip`. |
| `images[].url` | Absolute URL, or a path relative to the manifest URL. |
| `images[].size` | Image size in bytes (`OtaBegin.image_size`), at most 8 MiB. |
| `images[].sha256` | SHA-256 of the image, lowercase hex (`OtaBegin.sha256`). |
| `images[].signature` | Ed25519 signature over the image bytes, base64 (same as the `.bin.sig` file). The ML-DSA-87 image signature is only in the `.bin.mldsa87.sig` file. |

Unknown fields are ignored, so later releases can add some within format 1.

## Board marker

The three ESP32-C5 boards share chip ID `0x17`, so the image header alone
cannot tell their images apart. Since the release after 0.1.0, every app
image carries a board marker (`firmware/main/board_desc.c`): ESP-IDF's custom
app descriptor, which the linker places right after `esp_app_desc_t`, at a
fixed offset. Both image signatures cover it like every other byte, so a
signed image names the board it was built for.

| Offset | Size | Content |
|---|---|---|
| 288 | 4 | Magic `0x4442534E`, little-endian: the bytes `4E 53 42 44` (`NSBD`). |
| 292 | 2 | Version, little-endian u16: 1. Version 0 is not a marker. |
| 294 | 2 | `BoardModel` value, little-endian u16 (`proto/ns_board.proto`; `ESP32_C5_DEVKITC_1` is 2, `LILYGO_T_DISPLAY_C5` is 7). |
| 296 | 24 | Reserved, zero. |

Offset 288 is the image header (24 bytes), the first segment header (8) and
`esp_app_desc_t` (256). An image has a marker when bytes 288 to 291 are `NSBD`
and the version is 1 or higher. Later versions keep the first 8 bytes as they
are and may only use the reserved ones. Custom builds carry
`BOARD_MODEL_OTHER` (1). Images built before the marker existed, including
every release up to and including 0.1.0, have none.

`sign_release.py` refuses to sign an image whose marker is missing or names
another board model than the one it is signed for, and `--verify` checks the
marker of every image that has one. The CI build checks that every board's
image has the magic at offset 288.

## What the app checks

1. The manifest and image URLs use https, and the downloads stay within the
   size limits (256 KiB for the manifest and signatures, the listed size for
   an image).
2. The manifest signatures, against the key pairs built into the app: the
   Ed25519 and the ML-DSA-87 signature must both verify under the same pair
   (older apps, and iOS below 26, check the Ed25519 signature only). An app
   that can check ML-DSA-87 (Android builds with ML-DSA-87 support, the
   iPhone app on iOS 26 and later) refuses the release when
   `firmware-manifest.json.mldsa87.sig` is missing (404), cannot be
   downloaded (network error, timeout, a status other than 2xx, more than
   256 KiB), is not one line of valid base64 of exactly 4627 bytes, or does
   not verify with the manifest context under the same pair as the Ed25519
   signature. This is a hard failure with no Ed25519-only fallback: whether
   to require ML-DSA-87 depends only on the app and the OS, never on whether
   the server supplied the file.
3. That `version` is not below the highest `min_version` this phone has
   verified, and whether it has verified a higher `version` before (then it
   warns that the release host may be out of date and asks before installing).
4. That an image exists for the board's `board_model` and `chip`. Boards with
   `BOARD_MODEL_OTHER` have no official image and use "Install from file" (iPhone
   app only).
5. After download: size, SHA-256 (listed in the signed manifest), the
   image's Ed25519 signature, and that the image header names the board's
   chip and the manifest's `version`. Apps do not fetch the image's
   `.mldsa87.sig` here: the ML-DSA-87 manifest signature covers each image's
   `sha256`, which binds the image. The `.bin.mldsa87.sig` files are for
   "Install from file" and for `sign_release.py --verify`. Optionally, as
   defense in depth: when the image has a board marker, it must name the
   manifest entry's `board_model`.
6. That `version` is newer than the board's firmware. The same or an older
   version is installed only when the user explicitly asks for it.
7. After the restart: `Hello` reports the expected version; the previous
   version means the board went back to its old image. When the version cannot
   tell (the same version reinstalled, or a file without a version), the app
   keeps saying `Hello` for up to 20 seconds until the board reports
   `ota_image_confirmed`.

The board checks the SHA-256 again before it switches partitions.

"Install from file" takes an app image and, optionally, its `.sig` and
`.mldsa87.sig` files. Valid signatures from a trusted pair mark the file as
signed; an invalid one is refused. On iOS 26 and later both signatures are
needed, from the same pair, and one valid signature alone is refused. Below
iOS 26 the `.sig` alone decides and an `.mldsa87.sig` is ignored. After the
signature checks the app reads the board marker:

- Signed by a trusted pair, with a marker: the marker's model must equal the
  connected board's `BoardInfo.board_model`, or the file is refused. The
  model confirmation is then not needed. When the board reports
  `BOARD_MODEL_OTHER` or `BOARD_MODEL_UNSPECIFIED`, the app shows the
  marker's model and still asks the user to confirm.
- No marker (all releases up to and including 0.1.0, and custom builds made
  before the marker): the user must confirm the model, as before.
- Unsigned, with a marker: the marker is shown as a hint only; it proves
  nothing, and the unsigned warnings stay.

App versions that do not read the marker treat every file as having none,
which is safe. A signed 0.1.0 image has no marker, so it can still be
installed on another ESP32-C5 board if the user confirms the wrong model; on
a board that runs a newer release it is also older than the board's firmware
and needs the further confirmation below. An unsigned file, or one that is
not newer than the board's firmware, always needs a further explicit
confirmation.

## Limitations

- **Stale or replayed manifests.** A manifest has no expiry. A release host
  that serves an old but validly signed manifest (a stale cache, or a
  compromised host) can keep boards on an older release or offer a release
  that is newer than the board's but not the newest. `min_version` and the
  app's memory of the highest release it has verified narrow this, but a phone
  that never saw a newer manifest cannot tell.
- **One key pair, two kinds of data.** The same Ed25519 key signs manifests
  and images, with no context prefix. This is safe because the two cannot be
  confused: a manifest is JSON, an app image starts with the byte `0xE9` and
  the app parses each only in its own place. ML-DSA-87 signatures also carry
  a different context string for each kind, so one never verifies as the
  other.

## Signing

```sh
NS_SIGNING_KEY_FILE=path/to/ed25519.seed.b64 \
NS_MLDSA_SIGNING_KEY_FILE=path/to/mldsa87.seed.b64 \
scripts/sign-release.sh --public-key path/to/ed25519.pub --mldsa-public-key path/to/mldsa87.pub
```

Both keys are always required. `NS_SIGNING_KEY` holds the Ed25519 key (PEM
text, or base64 of the raw 32-byte seed) and `NS_MLDSA_SIGNING_KEY` the
ML-DSA-87 key (base64 of the 32-byte seed, nothing else); the `_FILE` forms
name a file holding the same. CI passes both from secrets of the protected
`release` environment (`docs/releasing.md`), and must pass `--public-key`
and `--mldsa-public-key` with the release pair (the script refuses to run
without them when `CI` is set), so a wrong secret is caught before anything
is uploaded. `--base-url` writes absolute image URLs;
without it the URLs are relative to the manifest. `--verify DIR` checks an
existing release folder against both public keys. The output folder is
emptied of earlier images, signatures and manifests first. The script refuses
an image without a board marker; `--allow-unmarked` lifts that for synthetic
test images (the fixture) and is never used for a release. An image whose
marker names the wrong board is refused either way.

The script needs `cryptography` 51.0 or later. `scripts/sign-release.sh`
uses `NS_SIGN_PYTHON` when set, otherwise the first of the ESP-IDF Python and
`python3` that has it; `scripts/requirements-sign.txt` says how to set up a
venv. `python -m unittest scripts/test_sign_release.py` tests the script.

`scripts/keys/dev-signing-key.pub` and `scripts/keys/dev-mldsa87-signing-key.pub`
are a development pair for local testing only. Release firmware is signed
with a separate pair that is never stored in the repository. The apps also
trust a backup pair, `scripts/keys/release-backup-signing-key.pub` and
`scripts/keys/release-backup-mldsa87-signing-key.pub`, for when the release
pair is lost or replaced (`docs/releasing.md`).

Secure boot (the chip verifying signatures itself) is not used yet; it is a
possible future option for sold units.
