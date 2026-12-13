#!/usr/bin/env python3
"""Tests for sign_release.py: signing, verifying and tampering, with
throwaway keys made for each test, plus the committed cross-language fixture.

Run from the repository root with a Python that has scripts/requirements-sign.txt:
  python -m unittest scripts/test_sign_release.py
"""

import base64
import contextlib
import hashlib
import io
import json
import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent))
import make_signing_fixture as fixture  # noqa: E402
import sign_release as sr  # noqa: E402
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey  # noqa: E402
from cryptography.hazmat.primitives.asymmetric.mldsa import MLDSA87PrivateKey  # noqa: E402

BOARDS = ("esp32c5-devkitc1", "esp32c3-devkitm1")
BAD_SIGNATURE = "signature does not match the public key"
# Environment variables the script reads; cleared for every test.
SCRIPT_VARIABLES = ("NS_SIGNING_KEY", "NS_SIGNING_KEY_FILE", "NS_MLDSA_SIGNING_KEY", "NS_MLDSA_SIGNING_KEY_FILE",
                    "CI", "SOURCE_DATE_EPOCH", "NS_MIN_VERSION", "NS_RELEASE_BASE_URL")


def seed_b64(key):
    """Base64 of a throwaway key's 32-byte seed, as the CI secrets hold it."""
    return base64.b64encode(key.private_bytes_raw()).decode()


def write_public(path, key, wrap=None):
    text = base64.b64encode(sr.raw_public(key.public_key())).decode()
    if wrap:
        text = "\n".join(text[i:i + wrap] for i in range(0, len(text), wrap))
    path.write_text(f"# test key\n{text}\n")
    return str(path)


def flip_signature(path):
    """Changes one byte of the signature in a .sig file, keeping it base64."""
    signature = bytearray(base64.b64decode(path.read_text().strip()))
    signature[0] ^= 1
    path.write_text(sr.encode_signature(bytes(signature)))


class SignReleaseTest(unittest.TestCase):

    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.temp = Path(temp.name)
        self.dist = self.temp / "dist"
        self.out = self.temp / "release"
        self.ed25519 = Ed25519PrivateKey.generate()
        self.mldsa = MLDSA87PrivateKey.generate()
        self.ed25519_pub = write_public(self.temp / "ed25519.pub", self.ed25519)
        self.mldsa_pub = write_public(self.temp / "mldsa.pub", self.mldsa, wrap=64)
        environment = mock.patch.dict(os.environ, clear=False)
        environment.start()
        self.addCleanup(environment.stop)
        for name in SCRIPT_VARIABLES:
            os.environ.pop(name, None)
        os.environ["NS_SIGNING_KEY"] = seed_b64(self.ed25519)
        os.environ["NS_MLDSA_SIGNING_KEY"] = seed_b64(self.mldsa)
        self.version = sr.project_version()
        for board in BOARDS:
            self.write_image(board)
        self.images = [f"network-survey-board-{board}-{self.version}.bin" for board in BOARDS]

    def write_image(self, board, board_model="own"):
        """A synthetic build of `board`, with its own board marker by default,
        the marker of another BoardModel value, or none (None)."""
        if board_model == "own":
            board_model = sr.board_model_values()[sr.BOARDS[board][0]]
        folder = self.dist / board
        folder.mkdir(parents=True, exist_ok=True)
        image = fixture.synthetic_image(sr.BOARDS[board][2], self.version, board_model=board_model)
        (folder / f"network-survey-board-{board}-app.bin").write_bytes(image)

    def run_script(self, *args):
        """Runs sign_release.main quietly; returns its exit code (0 = success)
        and keeps what it printed to stderr in self.error."""
        error = io.StringIO()
        code = 0
        with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(error):
            try:
                sr.main(list(args))
            except SystemExit as exit:
                code = exit.code
        self.error = error.getvalue()
        return code

    def assert_fails(self, code, message):
        """The run failed, and for the expected reason."""
        self.assertEqual(code, 1)
        self.assertIn(message, self.error)

    def sign(self, *extra):
        return self.run_script("--dist", str(self.dist), "--out", str(self.out), "--base-url", "", *extra)

    def verify(self, ed25519_pub=None, mldsa_pub=None):
        return self.run_script("--verify", str(self.out),
                               "--public-key", ed25519_pub or self.ed25519_pub,
                               "--mldsa-public-key", mldsa_pub or self.mldsa_pub)

    def sign_ok(self):
        self.assertEqual(self.sign("--public-key", self.ed25519_pub, "--mldsa-public-key", self.mldsa_pub), 0)

    def resign_manifest(self, manifest):
        """Writes a manifest and signs it validly, to isolate a per-image check."""
        body = (json.dumps(manifest, indent=2) + "\n").encode()
        sr.write_signed(self.out, sr.MANIFEST, body, self.ed25519, self.mldsa, sr.MANIFEST_CONTEXT)

    # Round trip

    def test_sign_and_verify(self):
        self.sign_ok()
        self.assertEqual(self.verify(), 0)
        names = sorted(path.name for path in self.out.iterdir())
        expected = [sr.MANIFEST] + self.images
        self.assertEqual(names, sorted(n + s for n in expected for s in ("", ".sig", ".mldsa87.sig")))
        for name in expected:
            text = (self.out / f"{name}.mldsa87.sig").read_text()
            self.assertTrue(text.endswith("\n") and text.count("\n") == 1)
            self.assertEqual(len(base64.b64decode(text.strip(), validate=True)), 4627)
        manifest = json.loads((self.out / sr.MANIFEST).read_bytes())
        self.assertEqual(manifest["format"], 1)
        self.assertEqual(set(manifest["images"][0]),
                         {"board", "board_model", "chip", "file", "url", "size", "sha256", "signature"})

    def test_manifest_is_reproducible_with_source_date_epoch(self):
        os.environ["SOURCE_DATE_EPOCH"] = fixture.SOURCE_DATE_EPOCH
        self.sign_ok()
        first = (self.out / sr.MANIFEST).read_bytes()
        self.sign_ok()
        self.assertEqual((self.out / sr.MANIFEST).read_bytes(), first)
        self.assertIn(b'"released": "2026-12-07T00:00:00Z"', first)

    def test_signing_removes_leftovers(self):
        self.out.mkdir()
        (self.out / "old.bin.mldsa87.sig").write_text("old\n")
        self.sign_ok()
        self.assertFalse((self.out / "old.bin.mldsa87.sig").exists())

    # Tampering

    def test_tampered_signature_files_fail(self):
        self.sign_ok()
        for name in [sr.MANIFEST] + self.images:
            for suffix in (sr.SIGNATURE_SUFFIX, sr.MLDSA87_SIGNATURE_SUFFIX):
                with self.subTest(file=name + suffix):
                    self.sign_ok()
                    flip_signature(self.out / (name + suffix))
                    self.assert_fails(self.verify(), f"{name}{suffix}: {BAD_SIGNATURE}")

    def test_tampered_manifest_image_signature_fails(self):
        self.sign_ok()
        manifest = json.loads((self.out / sr.MANIFEST).read_bytes())
        signature = bytearray(base64.b64decode(manifest["images"][1]["signature"]))
        signature[5] ^= 1
        manifest["images"][1]["signature"] = base64.b64encode(bytes(signature)).decode()
        self.resign_manifest(manifest)
        self.assert_fails(self.verify(), f"{self.images[1]}: {BAD_SIGNATURE}")

    def test_tampered_manifest_fails(self):
        self.sign_ok()
        path = self.out / sr.MANIFEST
        path.write_bytes(path.read_bytes().replace(b'"min_version": "0.0.0"', b'"min_version": "0.0.1"'))
        self.assert_fails(self.verify(), f"{sr.MANIFEST}.sig: {BAD_SIGNATURE}")

    def test_tampered_image_fails(self):
        self.sign_ok()
        path = self.out / self.images[0]
        data = bytearray(path.read_bytes())
        data[-1] ^= 1
        path.write_bytes(bytes(data))
        self.assert_fails(self.verify(), "size or SHA-256 differs")

    def test_missing_signature_files_fail(self):
        for name in [sr.MANIFEST] + self.images:
            for suffix in (sr.SIGNATURE_SUFFIX, sr.MLDSA87_SIGNATURE_SUFFIX):
                with self.subTest(file=name + suffix):
                    self.sign_ok()
                    (self.out / (name + suffix)).unlink()
                    self.assert_fails(self.verify(), "cannot read the release")

    # Contexts

    def write_mldsa(self, name, context):
        data = (self.out / name).read_bytes()
        (self.out / f"{name}.mldsa87.sig").write_text(sr.encode_signature(self.mldsa.sign(data, context)))

    def test_wrong_context_fails(self):
        cases = [(sr.MANIFEST, sr.IMAGE_CONTEXT), (self.images[0], sr.MANIFEST_CONTEXT)]
        for name, context in cases:
            with self.subTest(file=name):
                self.sign_ok()
                self.write_mldsa(name, context)
                self.assert_fails(self.verify(), f"{name}.mldsa87.sig: {BAD_SIGNATURE}")

    def test_empty_context_fails(self):
        for name in (sr.MANIFEST, self.images[0]):
            for context in (b"", None):
                with self.subTest(file=name, context=context):
                    self.sign_ok()
                    self.write_mldsa(name, context)
                    self.assert_fails(self.verify(), f"{name}.mldsa87.sig: {BAD_SIGNATURE}")

    def test_right_context_passes(self):
        self.sign_ok()
        self.write_mldsa(sr.MANIFEST, sr.MANIFEST_CONTEXT)
        self.write_mldsa(self.images[0], sr.IMAGE_CONTEXT)
        self.assertEqual(self.verify(), 0)

    def test_contexts_are_the_contract_strings(self):
        # The Android and iOS apps hard-code these bytes; a change here breaks them.
        self.assertEqual(sr.MANIFEST_CONTEXT, b"ns-scout-firmware-manifest-v1")
        self.assertEqual(sr.IMAGE_CONTEXT, b"ns-scout-firmware-image-v1")

    def test_swapped_image_signatures_fail(self):
        self.sign_ok()
        first, second = (self.out / f"{name}.mldsa87.sig" for name in self.images[:2])
        first_text, second_text = first.read_text(), second.read_text()
        first.write_text(second_text)
        second.write_text(first_text)
        self.assert_fails(self.verify(), BAD_SIGNATURE)

    # Board marker

    def test_board_model_values_match_the_proto(self):
        values = sr.board_model_values()
        self.assertEqual({board: values[model] for board, (model, _, _) in sr.BOARDS.items()}, {
            "esp32c5-devkitc1": 2, "xiao-esp32c5": 3, "esp32c6-devkitc1": 4,
            "esp32s3-devkitc1": 5, "esp32c3-devkitm1": 6, "lilygo-tdisplay-c5": 7,
        })
        self.assertEqual((values["UNSPECIFIED"], values["OTHER"]), (0, 1))

    def test_board_model_missing_from_the_proto_fails_cleanly(self):
        boards = dict(sr.BOARDS, **{"new-board": ("NOT_IN_PROTO", "ESP32_C5", 0x17)})
        with mock.patch.object(sr, "BOARDS", boards):
            self.assert_fails(self.sign(), "BoardModel NOT_IN_PROTO not found in proto/ns_board.proto")
            self.assert_fails(self.verify(), "BoardModel NOT_IN_PROTO not found in proto/ns_board.proto")

    def test_board_marker_matches_the_firmware(self):
        # firmware/main/board_desc.c writes the magic as a little-endian u32.
        source = (sr.ROOT / "firmware/main/board_desc.c").read_text()
        self.assertIn("0x4442534EU", source)
        self.assertEqual((0x4442534E).to_bytes(4, "little"), sr.BOARD_MARKER_MAGIC)
        self.assertEqual(sr.BOARD_MARKER_OFFSET, 288)
        self.assertIn('"-u ns_board_desc"', (sr.ROOT / "firmware/main/CMakeLists.txt").read_text())

    def test_board_marker_parsing(self):
        image = bytearray(fixture.synthetic_image(0x17, self.version, board_model=7))
        self.assertEqual(sr.board_marker(bytes(image)), 7)
        self.assertEqual(bytes(image[288:296]), b"NSBD\x01\x00\x07\x00")
        self.assertIsNone(sr.board_marker(fixture.synthetic_image(0x17, self.version)))
        self.assertIsNone(sr.board_marker(bytes(image[:300])))
        image[292] = 0  # version 0 is not a marker
        self.assertIsNone(sr.board_marker(bytes(image)))
        image[292] = 2  # later versions keep the board model in place
        self.assertEqual(sr.board_marker(bytes(image)), 7)

    def test_unmarked_image_needs_allow_unmarked(self):
        self.write_image(BOARDS[0], board_model=None)
        self.assert_fails(self.sign(), f"no board marker at offset {sr.BOARD_MARKER_OFFSET}")
        self.assertFalse((self.out / sr.MANIFEST).exists())
        self.assertEqual(self.sign("--allow-unmarked", "--public-key", self.ed25519_pub,
                                   "--mldsa-public-key", self.mldsa_pub), 0)
        self.assertEqual(self.verify(), 0)  # Releases from before the marker still verify.

    def test_wrong_board_marker_fails_signing(self):
        # A XIAO ESP32-C5 build (same chip ID) in the DevKitC-1 slot.
        self.write_image(BOARDS[0], board_model=3)
        for extra in ((), ("--allow-unmarked",)):
            with self.subTest(extra=extra):
                self.assert_fails(self.sign(*extra), "board marker names BoardModel 3, not ESP32_C5_DEVKITC_1 (2)")
                self.assertFalse((self.out / sr.MANIFEST).exists())

    def test_wrong_board_marker_fails_verify(self):
        self.sign_ok()
        data = fixture.synthetic_image(0x17, self.version, board_model=3)
        name = self.images[0]
        signature = sr.write_signed(self.out, name, data, self.ed25519, self.mldsa, sr.IMAGE_CONTEXT)
        manifest = json.loads((self.out / sr.MANIFEST).read_bytes())
        manifest["images"][0].update(size=len(data), sha256=hashlib.sha256(data).hexdigest(),
                                     signature=base64.b64encode(signature).decode())
        self.resign_manifest(manifest)
        self.assert_fails(self.verify(), f"{name}: board marker names BoardModel 3, not ESP32_C5_DEVKITC_1")

    # Keys

    def test_missing_private_key_fails(self):
        for name in ("NS_SIGNING_KEY", "NS_MLDSA_SIGNING_KEY"):
            with self.subTest(variable=name):
                saved = os.environ.pop(name)
                self.assert_fails(self.sign(), f"no key: set {name} or {name}_FILE")
                os.environ[name] = saved

    def test_private_key_files_work(self):
        for name in ("NS_SIGNING_KEY", "NS_MLDSA_SIGNING_KEY"):
            path = self.temp / f"{name}.b64"
            path.write_text(os.environ.pop(name) + "\n")
            path.chmod(0o600)
            os.environ[f"{name}_FILE"] = str(path)
        self.sign_ok()
        self.assertEqual(self.verify(), 0)

    def test_mldsa_key_must_be_a_seed(self):
        for value in (base64.b64encode(bytes(31)).decode(), base64.b64encode(bytes(64)).decode(), "not base64!",
                      "-----BEGIN PRIVATE KEY-----"):
            with self.subTest(value=value[:12]):
                os.environ["NS_MLDSA_SIGNING_KEY"] = value
                self.assertEqual(self.sign(), 1)
                self.assertIn("NS_MLDSA_SIGNING_KEY", self.error)

    def test_missing_public_key_fails(self):
        self.sign_ok()
        both = "pass both --public-key"
        self.assert_fails(self.run_script("--verify", str(self.out), "--public-key", self.ed25519_pub), both)
        self.assert_fails(self.run_script("--verify", str(self.out), "--mldsa-public-key", self.mldsa_pub), both)
        self.assert_fails(self.sign("--public-key", self.ed25519_pub), both)
        self.assert_fails(self.sign("--mldsa-public-key", self.mldsa_pub), both)

    def test_ci_needs_both_public_keys(self):
        os.environ["CI"] = "true"
        self.assert_fails(self.sign(), "in CI, pass --public-key and --mldsa-public-key")
        self.assert_fails(self.sign("--public-key", self.ed25519_pub), "in CI, pass --public-key and --mldsa-public-key")
        self.sign_ok()

    def test_signing_key_must_match_public_key(self):
        other_mldsa = write_public(self.temp / "other-mldsa.pub", MLDSA87PrivateKey.generate())
        other_ed25519 = write_public(self.temp / "other-ed25519.pub", Ed25519PrivateKey.generate())
        self.assert_fails(self.sign("--public-key", self.ed25519_pub, "--mldsa-public-key", other_mldsa),
                          "the ML-DSA-87 signing key does not match")
        self.assert_fails(self.sign("--public-key", other_ed25519, "--mldsa-public-key", self.mldsa_pub),
                          "the Ed25519 signing key does not match")
        self.assertFalse((self.out / sr.MANIFEST).exists())

    def test_mixed_pair_fails(self):
        self.sign_ok()
        other_mldsa = write_public(self.temp / "other-mldsa.pub", MLDSA87PrivateKey.generate())
        other_ed25519 = write_public(self.temp / "other-ed25519.pub", Ed25519PrivateKey.generate())
        self.assert_fails(self.verify(mldsa_pub=other_mldsa), f"{sr.MANIFEST}.mldsa87.sig: {BAD_SIGNATURE}")
        self.assert_fails(self.verify(ed25519_pub=other_ed25519), f"{sr.MANIFEST}.sig: {BAD_SIGNATURE}")

    def test_public_key_sizes_are_checked(self):
        # Each algorithm's file loaded as the other has the wrong size.
        self.sign_ok()
        self.assert_fails(self.verify(ed25519_pub=self.mldsa_pub, mldsa_pub=self.ed25519_pub),
                          "not a 32-byte Ed25519 public key")
        self.assert_fails(self.verify(mldsa_pub=self.ed25519_pub), "not a 2592-byte ML-DSA-87 public key")


class FixtureTest(unittest.TestCase):
    """test/fixtures/firmware-signing/ is what the app verifiers test against."""

    def test_fixture_verifies_with_the_dev_pair(self):
        with contextlib.redirect_stdout(io.StringIO()):
            sr.verify_dir(fixture.FIXTURE, sr.PublicKeys(
                sr.load_public_key(fixture.DEV_ED25519_PUBLIC, sr.ED25519),
                sr.load_public_key(fixture.DEV_MLDSA_PUBLIC, sr.MLDSA87)))

    def test_fixture_mldsa_signatures_use_the_contract_contexts(self):
        # Checked against literal strings, independent of sign_release.py's constants.
        public = sr.load_public_key(fixture.DEV_MLDSA_PUBLIC, sr.MLDSA87)
        manifest_bytes = (fixture.FIXTURE / sr.MANIFEST).read_bytes()
        files = [(sr.MANIFEST, b"ns-scout-firmware-manifest-v1")]
        files += [(image["file"], b"ns-scout-firmware-image-v1") for image in json.loads(manifest_bytes)["images"]]
        for name, context in files:
            with self.subTest(file=name):
                signature = base64.b64decode((fixture.FIXTURE / f"{name}.mldsa87.sig").read_text().strip(),
                                             validate=True)
                public.verify(signature, (fixture.FIXTURE / name).read_bytes(), context)

    def test_fixture_images_are_the_synthetic_images(self):
        manifest = json.loads((fixture.FIXTURE / sr.MANIFEST).read_bytes())
        self.assertEqual([image["board"] for image in manifest["images"]], list(fixture.FIXTURE_BOARDS))
        for image in manifest["images"]:
            expected = fixture.synthetic_image(sr.BOARDS[image["board"]][2], manifest["version"])
            self.assertEqual((fixture.FIXTURE / image["file"]).read_bytes(), expected)
            self.assertIsNone(sr.board_marker(expected))

    def dev_keys(self):
        return sr.PublicKeys(sr.load_public_key(fixture.DEV_ED25519_PUBLIC, sr.ED25519),
                             sr.load_public_key(fixture.DEV_MLDSA_PUBLIC, sr.MLDSA87))

    def test_board_marker_fixture(self):
        with contextlib.redirect_stdout(io.StringIO()):
            sr.verify_dir(fixture.MARKER_DIR, self.dev_keys())
        manifest = json.loads((fixture.MARKER_DIR / sr.MANIFEST).read_bytes())
        self.assertEqual([(i["board"], i["board_model"]) for i in manifest["images"]],
                         [("lilygo-tdisplay-c5", "LILYGO_T_DISPLAY_C5")])
        data = (fixture.MARKER_DIR / manifest["images"][0]["file"]).read_bytes()
        self.assertEqual(data, fixture.synthetic_image(0x17, manifest["version"], board_model=7))
        self.assertEqual(sr.board_marker(data), 7)
        self.assertEqual(int.from_bytes(data[12:14], "little"), 0x17)  # The same chip as the other C5 boards.

    def test_negative_fixture_signatures_are_refused(self):
        keys = self.dev_keys()
        manifest = (fixture.FIXTURE / sr.MANIFEST).read_bytes()

        def signature(name):
            text = (fixture.NEGATIVE_DIR / name).read_text()
            self.assertTrue(text.endswith("\n") and text.count("\n") == 1)
            data = base64.b64decode(text.strip(), validate=True)
            self.assertEqual(len(data), 4627)
            return data

        for name in (fixture.NEGATIVE_IMAGE_CONTEXT, fixture.NEGATIVE_OTHER_PAIR):
            with self.subTest(file=name), self.assertRaises(sr.InvalidSignature):
                keys.mldsa.verify(signature(name), manifest, b"ns-scout-firmware-manifest-v1")
        # Each is a real signature, wrong only in the way its name says.
        keys.mldsa.verify(signature(fixture.NEGATIVE_IMAGE_CONTEXT), manifest, b"ns-scout-firmware-image-v1")
        other = sr.load_public_key(fixture.NEGATIVE_DIR / fixture.NEGATIVE_OTHER_PUBLIC, sr.MLDSA87)
        other.verify(signature(fixture.NEGATIVE_OTHER_PAIR), manifest, b"ns-scout-firmware-manifest-v1")


if __name__ == "__main__":
    unittest.main()
