#!/usr/bin/env python3
"""Signs the OTA app images in dist/ and writes the release manifest.

Every image and the manifest get two signatures from one named key pair:
Ed25519 and ML-DSA-87 (FIPS 204, pure ML-DSA, with a context string). See
docs/release-manifest.md for the output format. Called by
scripts/sign-release.sh, which picks a Python whose `cryptography` has ML-DSA
(scripts/requirements-sign.txt).
"""

import argparse
import base64
import binascii
import hashlib
import json
import os
import re
import stat
import sys
from collections import namedtuple
from datetime import datetime, timezone
from pathlib import Path

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey, Ed25519PublicKey
from cryptography.hazmat.primitives.asymmetric.mldsa import MLDSA87PrivateKey, MLDSA87PublicKey

ROOT = Path(__file__).resolve().parent.parent
MANIFEST = "firmware-manifest.json"
FORMAT = 1

ED25519 = "Ed25519"
MLDSA87 = "ML-DSA-87"
# Suffixes appended to the signed file's name. Ed25519 keeps the plain .sig.
SIGNATURE_SUFFIX = ".sig"
MLDSA87_SIGNATURE_SUFFIX = ".mldsa87.sig"
# ML-DSA-87 context strings, one per kind of signed data. Ed25519 has none.
MANIFEST_CONTEXT = b"ns-scout-firmware-manifest-v1"
IMAGE_CONTEXT = b"ns-scout-firmware-image-v1"
PUBLIC_KEY_SIZES = {ED25519: 32, MLDSA87: 2592}
PUBLIC_KEY_TYPES = {ED25519: Ed25519PublicKey, MLDSA87: MLDSA87PublicKey}
SEED_SIZE = 32

# board id (as in build-all-targets.sh) -> BoardModel and Chip enum names
# (proto/ns_board.proto, without their prefixes) and the ESP image chip ID.
BOARDS = {
    "esp32c5-devkitc1": ("ESP32_C5_DEVKITC_1", "ESP32_C5", 0x17),
    "xiao-esp32c5": ("XIAO_ESP32_C5", "ESP32_C5", 0x17),
    "lilygo-tdisplay-c5": ("LILYGO_T_DISPLAY_C5", "ESP32_C5", 0x17),
    "esp32c6-devkitc1": ("ESP32_C6_GENERIC", "ESP32_C6", 0x0D),
    "esp32s3-devkitc1": ("ESP32_S3_GENERIC", "ESP32_S3", 0x09),
    "esp32c3-devkitm1": ("ESP32_C3_GENERIC", "ESP32_C3", 0x05),
}

# Board marker (firmware/main/board_desc.c): the custom app descriptor that
# ESP-IDF places right after esp_app_desc_t, at a fixed image offset. Layout:
# u32 magic (the bytes "NSBD"), u16 version, u16 BoardModel value, 24
# reserved bytes. Later versions keep the first 8 bytes and may only use the
# reserved ones. Images built before the marker existed have none.
BOARD_MARKER_OFFSET = 24 + 8 + 256
BOARD_MARKER_MAGIC = b"NSBD"
BOARD_MARKER_SIZE = 32

# The two public keys of one named key pair (release, backup or dev).
PublicKeys = namedtuple("PublicKeys", "ed25519 mldsa")


def fail(message):
    print(f"sign-release: {message}", file=sys.stderr)
    sys.exit(1)


def read_secret(name):
    """The value of the environment variable `name`, or the contents of the
    file that `name`_FILE points at. Never printed."""
    text = os.environ.get(name, "").strip()
    path = os.environ.get(f"{name}_FILE", "").strip()
    if not text and path:
        try:
            if Path(path).stat().st_mode & (stat.S_IRWXG | stat.S_IRWXO):
                print(f"sign-release: warning: {path} is readable by others (chmod 600 it)", file=sys.stderr)
            text = Path(path).read_text().strip()
        except OSError as error:
            fail(f"cannot read {name}_FILE: {error.strerror}")
    if not text:
        fail(f"no key: set {name} or {name}_FILE")
    return text


def decode_seed(text, name):
    try:
        seed = base64.b64decode(text, validate=True)
    except (binascii.Error, ValueError):
        fail(f"{name} is not valid base64")
    if len(seed) != SEED_SIZE:
        fail(f"{name} must hold a {SEED_SIZE}-byte seed")
    return seed


def load_ed25519_private_key():
    """NS_SIGNING_KEY or NS_SIGNING_KEY_FILE: PEM text, or base64 of the raw
    32-byte seed."""
    text = read_secret("NS_SIGNING_KEY")
    if text.startswith("-----BEGIN"):
        key = serialization.load_pem_private_key(text.encode(), password=None)
        if not isinstance(key, Ed25519PrivateKey):
            fail("NS_SIGNING_KEY is not an Ed25519 key")
        return key
    return Ed25519PrivateKey.from_private_bytes(decode_seed(text, "NS_SIGNING_KEY"))


def load_mldsa_private_key():
    """NS_MLDSA_SIGNING_KEY or NS_MLDSA_SIGNING_KEY_FILE: base64 of the
    32-byte ML-DSA-87 seed, nothing else."""
    text = read_secret("NS_MLDSA_SIGNING_KEY")
    return MLDSA87PrivateKey.from_seed_bytes(decode_seed(text, "NS_MLDSA_SIGNING_KEY"))


def load_public_key(path, algorithm):
    """A file holding a raw public key in base64. Lines starting with # are
    comments, and the base64 may be wrapped over several lines."""
    try:
        lines = [line.strip() for line in Path(path).read_text().splitlines()]
    except OSError as error:
        fail(f"cannot read {path}: {error.strerror}")
    try:
        data = base64.b64decode("".join(l for l in lines if l and not l.startswith("#")), validate=True)
    except (binascii.Error, ValueError):
        fail(f"{path}: not valid base64")
    if len(data) != PUBLIC_KEY_SIZES[algorithm]:
        fail(f"{path}: not a {PUBLIC_KEY_SIZES[algorithm]}-byte {algorithm} public key")
    return PUBLIC_KEY_TYPES[algorithm].from_public_bytes(data)


def load_public_keys(args):
    """Both public keys of one pair, from --public-key and --mldsa-public-key."""
    if not args.public_key or not args.mldsa_public_key:
        fail("pass both --public-key (Ed25519) and --mldsa-public-key (ML-DSA-87)")
    return PublicKeys(load_public_key(args.public_key, ED25519),
                      load_public_key(args.mldsa_public_key, MLDSA87))


def raw_public(public_key):
    if isinstance(public_key, Ed25519PublicKey):
        return public_key.public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw)
    return public_key.public_bytes_raw()


def encode_signature(signature):
    return base64.b64encode(signature).decode() + "\n"


def project_version():
    text = (ROOT / "firmware/CMakeLists.txt").read_text()
    match = re.search(r'set\(PROJECT_VER "([^"]+)"\)', text)
    if not match:
        fail("PROJECT_VER not found in firmware/CMakeLists.txt")
    return match.group(1)


def protocol_version():
    text = (ROOT / "proto/ns_board.proto").read_text()
    major = re.search(r"PROTOCOL_VERSION_MAJOR = (\d+);", text)
    minor = re.search(r"PROTOCOL_VERSION_MINOR = (\d+);", text)
    if not major or not minor:
        fail("ProtocolVersion not found in proto/ns_board.proto")
    return int(major.group(1)), int(minor.group(1))


def board_model_values():
    """BoardModel enum names (without BOARD_MODEL_) -> values, from the proto."""
    text = (ROOT / "proto/ns_board.proto").read_text()
    values = {name: int(value) for name, value in re.findall(r"\bBOARD_MODEL_(\w+) = (\d+);", text)}
    if not values:
        fail("BoardModel not found in proto/ns_board.proto")
    missing = sorted({model for model, _, _ in BOARDS.values()} - values.keys())
    if missing:
        fail(f"BoardModel {', '.join(missing)} not found in proto/ns_board.proto")
    return values


def board_marker(data):
    """The BoardModel value in an image's board marker, or None when the
    image has no marker (or one with version 0, which is not valid)."""
    marker = data[BOARD_MARKER_OFFSET:BOARD_MARKER_OFFSET + BOARD_MARKER_SIZE]
    if len(marker) != BOARD_MARKER_SIZE or marker[0:4] != BOARD_MARKER_MAGIC:
        return None
    if int.from_bytes(marker[4:6], "little") < 1:
        return None
    return int.from_bytes(marker[6:8], "little")


def released_time():
    """UTC now, or SOURCE_DATE_EPOCH for reproducible output."""
    epoch = os.environ.get("SOURCE_DATE_EPOCH")
    when = datetime.fromtimestamp(int(epoch), timezone.utc) if epoch else datetime.now(timezone.utc)
    return when.strftime("%Y-%m-%dT%H:%M:%SZ")


def parse_version(text):
    match = re.fullmatch(r"v?(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)(?:[-+].*)?", text or "")
    return tuple(int(part) for part in match.groups()) if match else None


def image_facts(data):
    """Chip ID and app version from an ESP-IDF app image header."""
    if len(data) < 80 or data[0] != 0xE9:
        return None, None
    chip_id = int.from_bytes(data[12:14], "little")
    if int.from_bytes(data[32:36], "little") != 0xABCD5432:
        return chip_id, None
    return chip_id, data[48:80].split(b"\0", 1)[0].decode(errors="replace")


def write_signed(out, name, data, ed25519, mldsa, context):
    """Writes `name` and its two signature files; returns the Ed25519 one."""
    signature = ed25519.sign(data)
    (out / name).write_bytes(data)  # Exactly the bytes that were checked and signed.
    (out / f"{name}{SIGNATURE_SUFFIX}").write_text(encode_signature(signature))
    (out / f"{name}{MLDSA87_SIGNATURE_SUFFIX}").write_text(encode_signature(mldsa.sign(data, context)))
    return signature


def sign(args):
    if os.environ.get("CI") and not (args.public_key and args.mldsa_public_key):
        fail("in CI, pass --public-key and --mldsa-public-key so a wrong signing secret is caught before upload")
    ed25519, mldsa = load_ed25519_private_key(), load_mldsa_private_key()
    expected = load_public_keys(args) if (args.public_key or args.mldsa_public_key) else None
    if expected:
        for name, key, public in ((ED25519, ed25519, expected.ed25519), (MLDSA87, mldsa, expected.mldsa)):
            if raw_public(key.public_key()) != raw_public(public):
                fail(f"the {name} signing key does not match the given {name} public key")
    version = project_version()
    major, minor = protocol_version()
    model_values = board_model_values()
    if args.min_version:
        floor, current = parse_version(args.min_version), parse_version(version)
        if not floor or not current or floor > current:
            fail(f"--min-version {args.min_version} must be a version no higher than {version}")
    dist = Path(args.dist)
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    # Never ship leftovers from an earlier run. The ".sig" suffix check also
    # matches the ML-DSA files, since "x.mldsa87.sig" has the suffix ".sig".
    for old in out.iterdir():
        if old.is_file() and (old.suffix in (".bin", ".sig") or old.name == MANIFEST):
            old.unlink()

    images = []
    for board, (model, chip, chip_id) in BOARDS.items():
        source = dist / board / f"network-survey-board-{board}-app.bin"
        if not source.exists():
            print(f"skip {board}: {source} not built")
            continue
        data = source.read_bytes()
        found_chip, found_version = image_facts(data)
        if found_chip != chip_id:
            fail(f"{source}: not an app image for {chip}")
        if found_version != version:
            fail(f"{source}: built as {found_version!r}, PROJECT_VER is {version!r}; rebuild first")
        marker = board_marker(data)
        if marker is None and not args.allow_unmarked:
            fail(f"{source}: no board marker at offset {BOARD_MARKER_OFFSET} (firmware/main/board_desc.c); "
                 "rebuild with this tree")
        if marker is not None and marker != model_values[model]:
            fail(f"{source}: board marker names BoardModel {marker}, not {model} ({model_values[model]})")
        name = f"network-survey-board-{board}-{version}.bin"
        signature = write_signed(out, name, data, ed25519, mldsa, IMAGE_CONTEXT)
        images.append({
            "board": board,
            "board_model": model,
            "chip": chip,
            "file": name,
            "url": args.base_url + name if args.base_url else name,
            "size": len(data),
            "sha256": hashlib.sha256(data).hexdigest(),
            "signature": base64.b64encode(signature).decode(),
        })
        print(f"signed {name} ({len(data)} bytes)")
    if not images:
        fail(f"no app images in {dist}; run scripts/build-all-targets.sh first")

    manifest = {
        "format": FORMAT,
        "name": "NS Scout firmware",
        "version": version,
        "min_version": args.min_version or "0.0.0",
        "protocol_major": major,
        "protocol_minor": minor,
        "released": released_time(),
        "images": images,
    }
    body = (json.dumps(manifest, indent=2) + "\n").encode()
    write_signed(out, MANIFEST, body, ed25519, mldsa, MANIFEST_CONTEXT)
    print(f"wrote {out / MANIFEST} for version {version}, {len(images)} image(s)")
    print(f"{ED25519} public key: {base64.b64encode(raw_public(ed25519.public_key())).decode()}")
    print(f"{MLDSA87} public key SHA-256: {hashlib.sha256(raw_public(mldsa.public_key())).hexdigest()}")
    if expected:
        verify_dir(out, expected)


def check_signature(public, signature_text, data, what, context=None):
    """Fails unless `signature_text` (base64) is a valid signature over `data`.
    `context` is the ML-DSA-87 context string; Ed25519 takes none."""
    try:
        signature = base64.b64decode(signature_text.strip(), validate=True)
        if isinstance(public, MLDSA87PublicKey):
            public.verify(signature, data, context)
        else:
            public.verify(signature, data)
    except (InvalidSignature, ValueError):
        fail(f"{what}: signature does not match the public key")


def check_signed_file(folder, name, data, keys, context):
    """Checks both signature files of `name`: `name`.sig and `name`.mldsa87.sig."""
    check_signature(keys.ed25519, (folder / f"{name}{SIGNATURE_SUFFIX}").read_text(), data,
                    f"{name}{SIGNATURE_SUFFIX}")
    check_signature(keys.mldsa, (folder / f"{name}{MLDSA87_SIGNATURE_SUFFIX}").read_text(), data,
                    f"{name}{MLDSA87_SIGNATURE_SUFFIX}", context)


def verify_dir(folder, keys):
    """Checks a release folder: both manifest signatures, and for each image
    its size, SHA-256, header, board marker (when it has one), the manifest's
    Ed25519 `signature` and both signature files."""
    folder = Path(folder)
    model_values = board_model_values()
    try:
        body = (folder / MANIFEST).read_bytes()
        check_signed_file(folder, MANIFEST, body, keys, MANIFEST_CONTEXT)
        manifest = json.loads(body)
        chips = {chip: chip_id for _, chip, chip_id in BOARDS.values()}
        for image in manifest["images"]:
            name = image["file"]
            if "/" in name or "\\" in name or name in ("", ".", ".."):
                fail(f"{name!r}: file names must not contain a path")
            data = (folder / name).read_bytes()
            if len(data) != image["size"] or hashlib.sha256(data).hexdigest() != image["sha256"]:
                fail(f"{name}: size or SHA-256 differs from the manifest")
            check_signature(keys.ed25519, image["signature"], data, name)
            check_signed_file(folder, name, data, keys, IMAGE_CONTEXT)
            found_chip, found_version = image_facts(data)
            if found_chip != chips.get(image["chip"]) or found_version != manifest["version"]:
                fail(f"{name}: image header does not match {image['chip']} {manifest['version']}")
            marker = board_marker(data)
            if marker is not None and marker != model_values.get(image["board_model"]):
                fail(f"{name}: board marker names BoardModel {marker}, not {image['board_model']}")
    except (OSError, ValueError, KeyError, TypeError) as error:
        fail(f"cannot read the release in {folder}: {error}")
    print(f"verified {MANIFEST} and {len(manifest['images'])} image(s), {ED25519} and {MLDSA87}")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--dist", default=str(ROOT / "dist"), help="build output (default: dist)")
    parser.add_argument("--out", default=str(ROOT / "dist/release"), help="release folder (default: dist/release)")
    parser.add_argument("--base-url", default=os.environ.get("NS_RELEASE_BASE_URL", ""),
                        help="prefix for image URLs; default: URLs relative to the manifest")
    parser.add_argument("--min-version", default=os.environ.get("NS_MIN_VERSION", ""),
                        help="oldest version still safe to install (default 0.0.0)")
    parser.add_argument("--public-key", help="Ed25519 public key file; after signing, verify against it")
    parser.add_argument("--mldsa-public-key", help="ML-DSA-87 public key file of the same pair")
    parser.add_argument("--allow-unmarked", action="store_true",
                        help="sign images without a board marker (test fixtures only)")
    parser.add_argument("--verify", metavar="DIR",
                        help="only verify a release folder (needs --public-key and --mldsa-public-key)")
    args = parser.parse_args(argv)
    if args.verify:
        verify_dir(args.verify, load_public_keys(args))
    else:
        sign(args)


if __name__ == "__main__":
    main()
