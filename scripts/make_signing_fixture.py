#!/usr/bin/env python3
"""Regenerates test/fixtures/firmware-signing/ with the DEV / TEST ONLY pair.

The fixture is real sign_release.py output over two synthetic app images, so
the Android and iOS verifiers can check that they accept exactly what the
release tooling writes. The dev seeds come only from the environment:

  NS_SIGNING_KEY_FILE=.../firmware-dev-ed25519.seed.b64 \\
  NS_MLDSA_SIGNING_KEY_FILE=.../firmware-dev-mldsa87.seed.b64 \\
  "$NS_SIGN_PYTHON" scripts/make_signing_fixture.py

It then verifies the result against scripts/keys/dev-*.pub and prints the
SHA-256 of every file for test/fixtures/firmware-signing/README.md.
"""

import hashlib
import os
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import sign_release  # noqa: E402

ROOT = sign_release.ROOT
FIXTURE = ROOT / "test/fixtures/firmware-signing"
DEV_ED25519_PUBLIC = ROOT / "scripts/keys/dev-signing-key.pub"
DEV_MLDSA_PUBLIC = ROOT / "scripts/keys/dev-mldsa87-signing-key.pub"
# 2026-12-07T00:00:00Z, so the manifest's "released" never changes.
SOURCE_DATE_EPOCH = "1796601600"
MIN_VERSION = "0.1.0"
IMAGE_SIZE = 1500
# The same two boards the iOS fixture has always used.
FIXTURE_BOARDS = ("esp32c5-devkitc1", "esp32c3-devkitm1")


def synthetic_image(chip_id, version, size=IMAGE_SIZE):
    """An app image header for `chip_id` and `version`, then a fixed byte
    pattern. A byte-for-byte port of the iOS test helper
    FirmwareReleaseFixture.image(chipID:version:size:)."""
    data = bytearray(112)
    data[0] = 0xE9  # ESP image magic
    data[1] = 3  # segment count
    data[12:14] = chip_id.to_bytes(2, "little")
    data[32:36] = (0xABCD5432).to_bytes(4, "little")  # app descriptor magic
    encoded = version.encode()
    data[48:48 + len(encoded)] = encoded
    project = b"network_survey_board"
    data[80:80 + len(project)] = project
    data.extend((index * 31 + 7) & 0xFF for index in range(112, size))
    return bytes(data)


def main():
    os.environ["SOURCE_DATE_EPOCH"] = SOURCE_DATE_EPOCH
    version = sign_release.project_version()
    FIXTURE.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as dist:
        for board in FIXTURE_BOARDS:
            chip_id = sign_release.BOARDS[board][2]
            folder = Path(dist) / board
            folder.mkdir()
            (folder / f"network-survey-board-{board}-app.bin").write_bytes(synthetic_image(chip_id, version))
        sign_release.main([
            "--dist", dist,
            "--out", str(FIXTURE),
            "--base-url", "",
            "--min-version", MIN_VERSION,
            "--public-key", str(DEV_ED25519_PUBLIC),
            "--mldsa-public-key", str(DEV_MLDSA_PUBLIC),
        ])
    print()
    for path in sorted(FIXTURE.iterdir()):
        if path.name != "README.md":
            print(f"| `{path.name}` | `{hashlib.sha256(path.read_bytes()).hexdigest()}` |")


if __name__ == "__main__":
    main()
