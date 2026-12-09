# Releasing firmware

Three GitHub Actions workflows live in `.github/workflows/`:

- `firmware.yml` runs on every branch push and pull request: the passive-only
  check, the text check, the host tests, the signing script tests, a check
  that the generated nanopb code matches `proto/ns_board.proto`, and a build
  of every board in the `espressif/idf:v6.0.1` container. Each board's
  `dist/<board>/` is kept as a build artifact.
- `release.yml` runs when a version tag is pushed. It runs `firmware.yml`,
  signs the OTA images and the manifest with Ed25519 and ML-DSA-87, publishes
  a GitHub Release and deploys the web installer to GitHub Pages.
- `installer.yml` runs only by hand. It deploys the web installer from the
  branch it runs on, with the images of a release that is already published,
  so a change to the page goes live without a firmware release.

## One-time setup

1. **Signing keys.** A release is signed with a pair of keys: Ed25519 and
   ML-DSA-87 (`release-manifest.md`, "Signatures"). Generate both on a
   trusted machine, offline if possible, with a Python that has
   `scripts/requirements-sign.txt`. Run this in an empty folder outside every
   repository; it writes the private seeds to files and prints nothing
   private. Set `NS_SIGN_PYTHON` to that Python first. The parentheses keep
   `umask 077` from staying set in your shell.

   ```sh
   (umask 077 && "${NS_SIGN_PYTHON:?set NS_SIGN_PYTHON first}" - <<'PY'
   import base64
   from cryptography.hazmat.primitives import serialization
   from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
   from cryptography.hazmat.primitives.asymmetric.mldsa import MLDSA87PrivateKey
   raw = serialization.Encoding.Raw
   ed25519, mldsa = Ed25519PrivateKey.generate(), MLDSA87PrivateKey.generate()
   def save(name, data):
       with open(name, "x") as file:
           file.write(base64.b64encode(data).decode() + "\n")
   save("ed25519.seed.b64", ed25519.private_bytes(raw, serialization.PrivateFormat.Raw,
                                                  serialization.NoEncryption()))
   save("ed25519.pub", ed25519.public_key().public_bytes(raw, serialization.PublicFormat.Raw))
   save("mldsa87.seed.b64", mldsa.private_bytes_raw())
   save("mldsa87.pub", mldsa.public_key().public_bytes_raw())
   PY
   )
   ```

2. **Secrets.** Add two repository secrets from the seed files. Reading them
   from the file keeps them out of shell history and the clipboard:

   ```sh
   gh secret set NS_FIRMWARE_SIGNING_KEY < ed25519.seed.b64
   gh secret set NS_FIRMWARE_MLDSA_SIGNING_KEY < mldsa87.seed.b64
   ```

   `NS_FIRMWARE_SIGNING_KEY` also accepts a PEM Ed25519 private key.
   `NS_FIRMWARE_MLDSA_SIGNING_KEY` accepts only the base64 seed. The workflow
   stops if either secret is missing.
3. **Public keys.** Commit the public values as
   `scripts/keys/release-signing-key.pub` (Ed25519) and
   `scripts/keys/release-mldsa87-signing-key.pub` (ML-DSA-87). Lines starting
   with `#` are comments, and the base64 may wrap over several lines. The
   release workflow verifies its own output against both files and stops
   before publishing if a secret does not match. The iOS and Android apps
   must embed the same pair to accept official updates.

   **Backup pair.** The apps also trust a backup pair,
   `scripts/keys/release-backup-signing-key.pub` and
   `scripts/keys/release-backup-mldsa87-signing-key.pub`, whose private halves
   are kept offline, so a lost release pair doesn't strand installed apps. To
   switch to it, set both secrets to the backup's private values and copy the
   backup's two public values into `release-signing-key.pub` and
   `release-mldsa87-signing-key.pub`. Always switch both halves together:
   the apps refuse an Ed25519 signature from one pair with an ML-DSA-87
   signature from another. After a leak of either half, retire the whole
   pair and remove it from both apps, since they trust it until they update.
   A new backup pair only reaches people through an app update.

   Apps from before ML-DSA-87 signing trust only the Ed25519 keys. They keep
   accepting releases as long as the Ed25519 half of the pair they know signs
   them.
4. **Pages.** In Settings > Pages, set the source to "GitHub Actions" and the
   custom domain to `install.networksurvey.app`, then tick Enforce HTTPS once
   the certificate is issued. In Settings > Environments > `github-pages`,
   allow deployments from tags matching `v*` for `release.yml`, and keep
   `main` allowed for `installer.yml` (by default only the default branch may
   deploy). In Cloudflare DNS for `networksurvey.app`, the record
   is `CNAME install -> christianrowlands.github.io`, DNS only (gray cloud):
   GitHub cannot issue the certificate through the Cloudflare proxy.
5. **Optional variable.** `NS_FIRMWARE_MIN_VERSION` (Settings > Secrets and
   variables > Actions > Variables) sets `min_version` in the manifest, the
   oldest release the app still installs. Leave it unset for `0.0.0`.

Nothing else is needed: the release step uses the workflow's own
`GITHUB_TOKEN`.

## Making a release

1. Set `PROJECT_VER` in `firmware/CMakeLists.txt` to the new version and
   commit.
2. Tag that commit with the same version and a leading `v`, then push the
   tag:

   ```sh
   git tag v0.2.0
   git push origin v0.2.0
   ```

The workflow refuses a tag that does not match `PROJECT_VER`. A version with a
pre-release part (`v0.2.0-beta.1`) is published as a GitHub pre-release and
does not update the web installer. The app looks for updates in the latest
full release.

### The first dual-signed release

App builds that check ML-DSA-87 refuse a manifest that has no
`.mldsa87.sig`. They read the manifest from `releases/latest`, so before any
of those builds ships (TestFlight, Play testing tracks or production):

1. Add the `NS_FIRMWARE_MLDSA_SIGNING_KEY` secret (One-time setup, step 2).
2. Publish a full release (no pre-release part) with a new `PROJECT_VER`.
3. Check that it is the latest release and has the new file:

   ```sh
   curl -sIL https://github.com/christianrowlands/network-survey-esp32/releases/latest/download/firmware-manifest.json.mldsa87.sig
   ```

   The last status line must be 200.

## What a release contains

| Asset | Use |
|---|---|
| `firmware-manifest.json` | Signed manifest the app reads (format: `release-manifest.md`). |
| `firmware-manifest.json.sig`, `firmware-manifest.json.mldsa87.sig` | The manifest's Ed25519 and ML-DSA-87 signatures. |
| `network-survey-board-<board>-<version>.bin` | Signed OTA app image per board, installed by the app over Bluetooth. |
| `network-survey-board-<board>-<version>.bin.sig`, `.bin.mldsa87.sig` | The image's Ed25519 and ML-DSA-87 signatures. |
| `network-survey-board-<board>-<version>-full-flash.bin` | Complete flash image per board for `esptool write-flash 0x0`, an alternative to the web installer. Not for OTA. |
| `network-survey-board-<board>-<version>.elf` | The build's symbols, to read a crash dump from a board running that release (`firmware/README.md`, "Crash dumps"). |

Image URLs in the manifest point at this release's download URLs, so the app
can fetch the manifest through `releases/latest/download/` and still get the
images of the release that manifest belongs to.

## Web installer

For a full release the workflow runs `flasher/stage.sh` on the freshly built
images and deploys the result to GitHub Pages
(`https://install.networksurvey.app/`), replacing the previous
version. See `flasher/README.md` for the page itself.

To publish a change to the page without a firmware release, merge it to
`main`, then in Actions > installer > Run workflow, run it on `main`. It
stages the page with the full flash images of the latest full release (or the
tag you enter) and deploys it. The firmware the page installs and the
firmware the app offers stay the same. `flasher/stage-release.sh` does the
staging and works locally too, with the `gh` CLI signed in.

## Adding a board

Besides the steps in `flasher/README.md`, add the board to `BOARDS` in
`scripts/sign_release.py`. The release workflow stops if a board it built has
no signed image.
