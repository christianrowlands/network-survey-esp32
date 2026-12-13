# Firmware signing fixture

Real output of `scripts/sign_release.py`, signed with the DEV / TEST ONLY key
pair, over two synthetic app images. The Android and iOS verifiers test
against these files to check that they accept exactly what the release
tooling writes, and refuse the negative cases below. The format is in
`docs/release-manifest.md`.

- The top level is a two-image release whose images have no board marker,
  like every release up to and including 0.1.0.
- `board-marker/` is a one-image release for `lilygo-tdisplay-c5` whose image
  carries a board marker.
- `negative/` holds signatures every verifier must refuse.

Never trust the dev pair for real firmware.

## Keys

| Key | File | SHA-256 of the raw public key |
|---|---|---|
| Ed25519 (32 bytes) | `scripts/keys/dev-signing-key.pub` | `2bb6b6df3eaa1d3aa88e01af5f4b65794bbb778f11f457ab88a31a7caa994fdb` |
| ML-DSA-87 (2592 bytes) | `scripts/keys/dev-mldsa87-signing-key.pub` | `8633aaf05c058dc9aeb29a4524449ea8f45fdbc0314856eedbe8c17ad872ae5e` |

ML-DSA-87 contexts: `ns-scout-firmware-manifest-v1` for the manifest,
`ns-scout-firmware-image-v1` for the images. Ed25519 has no context.

## Files

| File | SHA-256 |
|---|---|
| `board-marker/firmware-manifest.json` | `ce6254d9c3823c4e7db67fa375de0c3b68d14a18fe82423b4ae9c58046bc95b0` |
| `board-marker/firmware-manifest.json.mldsa87.sig` | `ef691d528743f104baf33bc33104290209ac7b9aa8f6022894b018373d576cd3` |
| `board-marker/firmware-manifest.json.sig` | `5b7e6cd729c3e902a0f3074591bd27b5bdbae93c1f21f49b7d3066c59e52ecf8` |
| `board-marker/network-survey-board-lilygo-tdisplay-c5-0.1.0.bin` | `2cad3ba448e439bc46a4e4a476ca38a77531e32eb5a223a31be21ec0d23e9a07` |
| `board-marker/network-survey-board-lilygo-tdisplay-c5-0.1.0.bin.mldsa87.sig` | `b7cacdc29c5e87c235d02431a3f987f3b24fac68e15dc8afe4bd342115249c85` |
| `board-marker/network-survey-board-lilygo-tdisplay-c5-0.1.0.bin.sig` | `1e9b6d895dcec645d5fe2f59987fa8dbb88dd7d5c2b3c49e08ca8ee480edd978` |
| `firmware-manifest.json` | `ee3455ff677f3a34f656bfd93d709d3c22c10867ac05fea294d437e547ef5cd0` |
| `firmware-manifest.json.mldsa87.sig` | `d39e1445b006933aef67c7f6a78db449f2b60814c53a3bb6aa3bcee114e2300c` |
| `firmware-manifest.json.sig` | `9303dbf07c0382fe8f9907300e8c30f063336e096cd59faa5947b6c1db317ea6` |
| `negative/firmware-manifest.json.image-context.mldsa87.sig` | `1ecf621ee2d615095973d5923bd0ab0033c211e01bcd17fe5db9d05c9c63dfaa` |
| `negative/firmware-manifest.json.other-pair.mldsa87.sig` | `49b31de18f0de829647ae2642989e08b7915b7300990f967d077d87d6ac9b575` |
| `negative/other-pair-mldsa87-signing-key.pub` | `83995fd039de1fd62d94b534dd9667dbb4bfa91f3d5b6071d6becf5e63df02a3` |
| `network-survey-board-esp32c3-devkitm1-0.1.0.bin` | `7c54bfc54a13947cf12795c9321d60872e8ff209f7cf6cdb68c3ce57046e560c` |
| `network-survey-board-esp32c3-devkitm1-0.1.0.bin.mldsa87.sig` | `31c97fbaaa63d371bd4f8a54482858529cf28f8f410341e5539bf3eee9e2b97f` |
| `network-survey-board-esp32c3-devkitm1-0.1.0.bin.sig` | `bf0c6e2d21500841f2f65bf39eec42f9e540a831821b591a28f6620d30490ed9` |
| `network-survey-board-esp32c5-devkitc1-0.1.0.bin` | `74cc0b741c921c651c145809f40366c04f41c257711890b4d3ca3d073803b733` |
| `network-survey-board-esp32c5-devkitc1-0.1.0.bin.mldsa87.sig` | `61721766046ebac3e48464231071a0bb280cdd4b5e86aa856aec51abce4d7858` |
| `network-survey-board-esp32c5-devkitc1-0.1.0.bin.sig` | `d021fa44dc80c4b947599eb158505a885cafb425c6dda27ae9d8cfe985138500` |

ML-DSA-87 signing is randomized, so a new `.mldsa87.sig` differs every time
it is made, even with the same key and data. The generator keeps every
earlier `.mldsa87.sig` that still verifies over its file, so regenerating
an unchanged fixture changes nothing; a file whose signed data changed gets
new signature bytes. Verifiers must verify these signatures, never compare
their bytes. The images, the manifests and the Ed25519 signatures are
deterministic.

## Images

Each image is 1500 bytes, built by `synthetic_image` in
`scripts/make_signing_fixture.py`, a byte-for-byte port of the iOS test
helper `FirmwareReleaseFixture.image(chipID:version:size:)`:

| Offset | Bytes |
|---|---|
| 0 | `0xE9` (ESP image magic) |
| 1 | `3` (segment count) |
| 12 to 13 | chip ID, little-endian: `0x0017` for `esp32c5-devkitc1` (ESP32-C5), `0x0005` for `esp32c3-devkitm1` (ESP32-C3) |
| 32 to 35 | `32 54 CD AB` (app descriptor magic `0xABCD5432`) |
| 48 | version, ASCII (`0.1.0`), then zeros |
| 80 | `network_survey_board`, ASCII, then zeros |
| 112 to 1499 | byte `i` is `(i * 31 + 7) & 0xFF` |

Every other byte of the first 112 is zero. The manifests use
`SOURCE_DATE_EPOCH=1796601600` (`2026-12-07T00:00:00Z`), `min_version`
`0.1.0`, relative image URLs, and the `PROJECT_VER` and protocol version of
the tree they were made from (0.1.0 and 1.1 here).

The `board-marker/` image is built the same way with chip ID `0x0017`
(`synthetic_image(0x17, "0.1.0", board_model=7)`), then bytes 288 to 319 are
replaced by the board marker (`docs/release-manifest.md`, "Board marker"):

| Offset | Bytes |
|---|---|
| 288 to 291 | `4E 53 42 44` (`NSBD`, magic `0x4442534E` little-endian) |
| 292 to 293 | `01 00` (version 1) |
| 294 to 295 | `07 00` (`BOARD_MODEL_LILYGO_T_DISPLAY_C5`) |
| 296 to 319 | zeros |

Its chip ID is the same as the other ESP32-C5 boards', so only the marker
tells them apart. A verifier that reads the marker must accept this image,
signed by the dev pair, for a board reporting `LILYGO_T_DISPLAY_C5`, and
refuse it for `ESP32_C5_DEVKITC_1` or `XIAO_ESP32_C5`. The top-level images
have no marker (bytes 288 to 291 are the byte pattern, not `NSBD`), so they
must take the confirm-the-model path.

## Negative cases

A verifier that checks ML-DSA-87 must refuse the release in every case
below. Each one starts from the top-level files; the change is made in the
test, except for cases 7 and 8, whose files are in `negative/`. None of them
may fall back to Ed25519 only: whether ML-DSA-87 is required depends on the
app and the OS, never on what the server returns.

1. `firmware-manifest.json.mldsa87.sig` is absent (HTTP 404, or no file).
2. Its download fails (network error, timeout, a status other than 2xx) or is
   larger than 256 KiB.
3. It is empty, is not valid base64, or decodes to a length other than 4627
   bytes.
4. One byte of the decoded signature is flipped.
5. One byte of `firmware-manifest.json` is flipped, with both signatures
   unchanged.
6. An image's `.bin.mldsa87.sig` is served as the manifest's.
7. `negative/firmware-manifest.json.image-context.mldsa87.sig` is served as
   the manifest's: a real dev-pair signature over the manifest, made with the
   image context `ns-scout-firmware-image-v1`.
8. `negative/firmware-manifest.json.other-pair.mldsa87.sig` is served as the
   manifest's, next to the dev Ed25519 signature: a real manifest-context
   signature from another key pair (mixed pair). Its public key,
   `negative/other-pair-mldsa87-signing-key.pub`, is there only so a test can
   show the signature is genuine; trust it nowhere.

For "Install from file" the same rules apply to an image's `.bin.mldsa87.sig`
on iOS 26 and later, plus one more case:

9. The `board-marker/` image, with its valid dev-pair signatures, offered to
   a board that reports `ESP32_C5_DEVKITC_1` or `XIAO_ESP32_C5`.

## Regenerating

From the repository root, with a Python that has
`scripts/requirements-sign.txt` and the dev seeds in files (never on the
command line):

```sh
NS_SIGNING_KEY_FILE=path/to/firmware-dev-ed25519.seed.b64 \
NS_MLDSA_SIGNING_KEY_FILE=path/to/firmware-dev-mldsa87.seed.b64 \
"$NS_SIGN_PYTHON" scripts/make_signing_fixture.py
```

It writes the images, signs them, verifies the result against the two dev
public keys, writes `negative/` and prints the table above. Update the
table, then copy the files to the app test suites again.
