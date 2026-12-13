#!/usr/bin/env python3
"""Regenerates test/fixtures/firmware-signing/ with the DEV / TEST ONLY pair.

The fixture is real sign_release.py output over two synthetic app images, so
the Android and iOS verifiers can check that they accept exactly what the
release tooling writes. board-marker/ is a one-image release whose image
carries a board marker, and negative/ holds two signatures every verifier
must refuse. The dev seeds come only from the environment:

  NS_SIGNING_KEY_FILE=.../firmware-dev-ed25519.seed.b64 \\
  NS_MLDSA_SIGNING_KEY_FILE=.../firmware-dev-mldsa87.seed.b64 \\
  "$NS_SIGN_PYTHON" scripts/make_signing_fixture.py

It then verifies the result against scripts/keys/dev-*.pub and prints the
SHA-256 of every file for test/fixtures/firmware-signing/README.md.

ML-DSA-87 signing is randomized, so every earlier .mldsa87.sig that still
verifies over its file is put back: regenerating changes only what changed.
"""

import base64
import hashlib
import os
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import sign_release  # noqa: E402
from cryptography.exceptions import InvalidSignature  # noqa: E402
from cryptography.hazmat.primitives.asymmetric.mldsa import MLDSA87PrivateKey  # noqa: E402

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
# board-marker/: an ESP32-C5 board whose image other C5 boards must refuse.
MARKER_DIR = FIXTURE / "board-marker"
MARKER_BOARD = "lilygo-tdisplay-c5"
NEGATIVE_DIR = FIXTURE / "negative"
NEGATIVE_IMAGE_CONTEXT = "firmware-manifest.json.image-context.mldsa87.sig"
NEGATIVE_OTHER_PAIR = "firmware-manifest.json.other-pair.mldsa87.sig"
NEGATIVE_OTHER_PUBLIC = "other-pair-mldsa87-signing-key.pub"


def board_marker_bytes(board_model):
    """The 32-byte board marker of firmware/main/board_desc.c."""
    return (sign_release.BOARD_MARKER_MAGIC + (1).to_bytes(2, "little") + board_model.to_bytes(2, "little")
            + bytes(sign_release.BOARD_MARKER_SIZE - 8))


def synthetic_image(chip_id, version, size=IMAGE_SIZE, board_model=None):
    """An app image header for `chip_id` and `version`, then a fixed byte
    pattern. A byte-for-byte port of the iOS test helper
    FirmwareReleaseFixture.image(chipID:version:size:). With `board_model`
    (a BoardModel value), the board marker replaces bytes 288 to 319."""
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
    if board_model is not None:
        start = sign_release.BOARD_MARKER_OFFSET
        data[start:start + sign_release.BOARD_MARKER_SIZE] = board_marker_bytes(board_model)
    return bytes(data)


def mldsa_verifies(public, text, data, context):
    try:
        public.verify(base64.b64decode(text.strip(), validate=True), data, context)
        return True
    except (InvalidSignature, ValueError):
        return False


def saved_signatures(folder):
    """The .mldsa87.sig files in `folder` (not its subfolders), by name."""
    if not folder.is_dir():
        return {}
    return {path.name: path.read_text() for path in folder.glob(f"*{sign_release.MLDSA87_SIGNATURE_SUFFIX}")}


def restore_signatures(folder, saved, public):
    """Puts back each saved signature that still verifies over its file."""
    for name, text in saved.items():
        signed = folder / name[:-len(sign_release.MLDSA87_SIGNATURE_SUFFIX)]
        if not signed.is_file() or not (folder / name).is_file():
            continue
        context = sign_release.MANIFEST_CONTEXT if signed.name == sign_release.MANIFEST else sign_release.IMAGE_CONTEXT
        if mldsa_verifies(public, text, signed.read_bytes(), context):
            (folder / name).write_text(text)


def sign_release_folder(out, images, extra=()):
    """Signs `images` ({board: image bytes}) into `out` with sign_release.py,
    keeping the earlier ML-DSA-87 signatures that still verify."""
    public = sign_release.load_public_key(DEV_MLDSA_PUBLIC, sign_release.MLDSA87)
    saved = saved_signatures(out)
    with tempfile.TemporaryDirectory() as dist:
        for board, image in images.items():
            folder = Path(dist) / board
            folder.mkdir()
            (folder / f"network-survey-board-{board}-app.bin").write_bytes(image)
        sign_release.main([
            "--dist", dist,
            "--out", str(out),
            "--base-url", "",
            "--min-version", MIN_VERSION,
            "--public-key", str(DEV_ED25519_PUBLIC),
            "--mldsa-public-key", str(DEV_MLDSA_PUBLIC),
            *extra,
        ])
    restore_signatures(out, saved, public)
    sign_release.verify_dir(out, sign_release.PublicKeys(
        sign_release.load_public_key(DEV_ED25519_PUBLIC, sign_release.ED25519), public))


def write_negative(manifest):
    """Two manifest ML-DSA-87 signatures that cannot be made by mutating the
    fixture: one with the image context, one from another key pair. The
    other pair's private key exists only while this runs; its public key is
    saved so a test can tell a real signature from garbage."""
    NEGATIVE_DIR.mkdir(exist_ok=True)
    dev = sign_release.load_public_key(DEV_MLDSA_PUBLIC, sign_release.MLDSA87)
    path = NEGATIVE_DIR / NEGATIVE_IMAGE_CONTEXT
    if not (path.is_file() and mldsa_verifies(dev, path.read_text(), manifest, sign_release.IMAGE_CONTEXT)):
        signature = sign_release.load_mldsa_private_key().sign(manifest, sign_release.IMAGE_CONTEXT)
        path.write_text(sign_release.encode_signature(signature))
    path, public_path = NEGATIVE_DIR / NEGATIVE_OTHER_PAIR, NEGATIVE_DIR / NEGATIVE_OTHER_PUBLIC
    if path.is_file() and public_path.is_file():
        other = sign_release.load_public_key(public_path, sign_release.MLDSA87)
        if mldsa_verifies(other, path.read_text(), manifest, sign_release.MANIFEST_CONTEXT):
            return
    key = MLDSA87PrivateKey.generate()
    path.write_text(sign_release.encode_signature(key.sign(manifest, sign_release.MANIFEST_CONTEXT)))
    public_path.write_text("# Throwaway ML-DSA-87 key for the mixed-pair negative case; trust it nowhere.\n"
                           + base64.b64encode(key.public_key().public_bytes_raw()).decode() + "\n")


def main():
    os.environ["SOURCE_DATE_EPOCH"] = SOURCE_DATE_EPOCH
    version = sign_release.project_version()
    FIXTURE.mkdir(parents=True, exist_ok=True)
    # The top-level images predate the board marker and keep their bytes.
    sign_release_folder(FIXTURE, {board: synthetic_image(sign_release.BOARDS[board][2], version)
                                  for board in FIXTURE_BOARDS}, ["--allow-unmarked"])
    model = sign_release.board_model_values()[sign_release.BOARDS[MARKER_BOARD][0]]
    MARKER_DIR.mkdir(exist_ok=True)
    sign_release_folder(MARKER_DIR, {MARKER_BOARD: synthetic_image(sign_release.BOARDS[MARKER_BOARD][2], version,
                                                                   board_model=model)})
    write_negative((FIXTURE / sign_release.MANIFEST).read_bytes())
    print()
    for path in sorted(p for p in FIXTURE.rglob("*") if p.is_file() and p.name != "README.md"):
        print(f"| `{path.relative_to(FIXTURE).as_posix()}` | `{hashlib.sha256(path.read_bytes()).hexdigest()}` |")


if __name__ == "__main__":
    main()
