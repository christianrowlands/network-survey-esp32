# Firmware signing fixture

Real output of `scripts/sign_release.py`, signed with the DEV / TEST ONLY key
pair, over two synthetic app images. The Android and iOS verifiers test
against these files to check that they accept exactly what the release
tooling writes. The format is in `docs/release-manifest.md`.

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
| `firmware-manifest.json` | `ee3455ff677f3a34f656bfd93d709d3c22c10867ac05fea294d437e547ef5cd0` |
| `firmware-manifest.json.mldsa87.sig` | `d39e1445b006933aef67c7f6a78db449f2b60814c53a3bb6aa3bcee114e2300c` |
| `firmware-manifest.json.sig` | `9303dbf07c0382fe8f9907300e8c30f063336e096cd59faa5947b6c1db317ea6` |
| `network-survey-board-esp32c3-devkitm1-0.1.0.bin` | `7c54bfc54a13947cf12795c9321d60872e8ff209f7cf6cdb68c3ce57046e560c` |
| `network-survey-board-esp32c3-devkitm1-0.1.0.bin.mldsa87.sig` | `31c97fbaaa63d371bd4f8a54482858529cf28f8f410341e5539bf3eee9e2b97f` |
| `network-survey-board-esp32c3-devkitm1-0.1.0.bin.sig` | `bf0c6e2d21500841f2f65bf39eec42f9e540a831821b591a28f6620d30490ed9` |
| `network-survey-board-esp32c5-devkitc1-0.1.0.bin` | `74cc0b741c921c651c145809f40366c04f41c257711890b4d3ca3d073803b733` |
| `network-survey-board-esp32c5-devkitc1-0.1.0.bin.mldsa87.sig` | `61721766046ebac3e48464231071a0bb280cdd4b5e86aa856aec51abce4d7858` |
| `network-survey-board-esp32c5-devkitc1-0.1.0.bin.sig` | `d021fa44dc80c4b947599eb158505a885cafb425c6dda27ae9d8cfe985138500` |

ML-DSA-87 signing is randomized, so the `.mldsa87.sig` files (and their
hashes above) change every time the fixture is regenerated, even with the
same key and data. Verifiers must verify these signatures, never compare
their bytes. The images, the manifest and the Ed25519 signatures stay the
same.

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

Every other byte of the first 112 is zero. The manifest uses
`SOURCE_DATE_EPOCH=1796601600` (`2026-12-07T00:00:00Z`), `min_version`
`0.1.0`, relative image URLs, and the `PROJECT_VER` and protocol version of
the tree it was made from (0.1.0 and 1.1 here).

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
public keys and prints the table above. Update the table, then copy the files
to the app test suites again.
