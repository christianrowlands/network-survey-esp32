# Releasing firmware

Three GitHub Actions workflows live in `.github/workflows/`:

- `firmware.yml` runs on every branch push and pull request: the passive-only
  check, the text check, the host tests, the signing script tests, a check
  that the generated nanopb code matches `proto/ns_board.proto`, and a build
  of every board in the `espressif/idf:v6.0.1` container. Each board's
  `dist/<board>/` is kept as a build artifact.
- `release.yml` runs when a version tag is pushed. It checks that the tagged
  commit is on `main`, runs `firmware.yml`, then waits for approval of the
  protected `release` environment, signs the OTA images and the manifest with
  Ed25519 and ML-DSA-87, publishes a GitHub Release and deploys the web
  installer to GitHub Pages.
- `installer.yml` runs only by hand. It deploys the web installer from the
  branch it runs on, with the images of a release that is already published,
  so a change to the page goes live without a firmware release.

Every action is pinned to a full commit SHA with its version in a comment,
and the build container to a digest, so a moved tag cannot change what runs
next to the signing keys. `firmware.yml` fails when a `uses:` or
`container:` line is not pinned. Dependabot (`.github/dependabot.yml`) opens
one weekly pull request that updates the action SHAs; it does not update the
container, so bump that digest by hand (the comment above `container:` in
`firmware.yml` says how). Composite actions such as `upload-pages-artifact`
still call other actions by their own references, which this repository
cannot pin.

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

2. **Secrets.** Create the `release` environment first (step 3), then add
   the two secrets to it from the seed files, never as repository secrets.
   Reading them from the file keeps them out of shell history and the
   clipboard:

   ```sh
   gh secret set NS_FIRMWARE_SIGNING_KEY --env release < ed25519.seed.b64
   gh secret set NS_FIRMWARE_MLDSA_SIGNING_KEY --env release < mldsa87.seed.b64
   ```

   `NS_FIRMWARE_SIGNING_KEY` also accepts a PEM Ed25519 private key.
   `NS_FIRMWARE_MLDSA_SIGNING_KEY` accepts only the base64 seed. The workflow
   stops if either secret is missing.
3. **Protect the signing keys.** `release.yml` comes from the tagged commit,
   so anyone who can push a tag could otherwise run their own copy of it, or
   of the signing scripts, with the keys loaded. The workflow cannot protect
   itself; these repository settings do, and the owner must apply them by
   hand. Apply them before the next tag. The `tag` job refuses to go on
   while the `release` environment is missing, has no required reviewer,
   allows anything other than the tag rule `v*`, or lets administrators
   bypass it, so a release fails until sub-steps 1 and 3 are done. It cannot
   see repository-level secrets, though: until sub-step 2 is done they stay
   readable by every workflow, including one in a commit that never reaches
   the environment.

   1. Settings > Environments > New environment, named `release`. Turn on
      Required reviewers and add yourself. Leave "Prevent self-review" off
      when you are the only maintainer. Under Deployment branches and tags,
      choose Selected branches and tags and add the single tag rule `v*`.
      Turn off "Allow administrators to bypass configured protection rules"
      if it is offered.
   2. Keep the signing secrets only in that environment. If they were ever
      added at repository level, move them (step 2) and delete the
      repository copies, since a repository secret is readable by any
      workflow, with or without an environment:

      ```sh
      gh secret delete NS_FIRMWARE_SIGNING_KEY
      gh secret delete NS_FIRMWARE_MLDSA_SIGNING_KEY
      gh secret list               # must not list either secret
      gh secret list --env release # must list both
      ```

   3. Settings > Rules > Rulesets > New ruleset > New tag ruleset, targeting
      `refs/tags/v*`: restrict creations, updates and deletions, with only
      the repository admin on the bypass list.
   4. Recommended: a branch ruleset on `main` that blocks force pushes and
      deletion and requires a pull request. Without it, "on main" means
      little when anyone with write access can push to `main`.

   Before approving a `release` deployment, check that the `tag` job passed,
   that the tag is the version you meant to release, and that the commit is
   on `main` (`git branch -r --contains <sha>`, or the commit page on
   GitHub). Approve nothing you did not tag yourself.
4. **Public keys.** Commit the public values as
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
   switch to it, set both `release` environment secrets to the backup's
   private values and copy the backup's two public values into
   `release-signing-key.pub` and `release-mldsa87-signing-key.pub`. Always
   switch both halves together: the apps refuse an Ed25519 signature from one
   pair with an ML-DSA-87 signature from another. After a leak of either
   half, retire the whole pair and remove it from both apps, since they trust
   it until they update. A new backup pair only reaches people through an app
   update.

   Apps from before ML-DSA-87 signing trust only the Ed25519 keys. They keep
   accepting releases as long as the Ed25519 half of the pair they know signs
   them.
5. **Pages.** In Settings > Pages, set the source to "GitHub Actions" and the
   custom domain to `install.networksurvey.app`, then tick Enforce HTTPS once
   the certificate is issued. In Settings > Environments > `github-pages`,
   allow deployments from tags matching `v*` for `release.yml`, and keep
   `main` allowed for `installer.yml` (by default only the default branch may
   deploy). The signing job uses the separate `release` environment (step
   3); `github-pages` holds no secrets. In Cloudflare DNS for
   `networksurvey.app`, the record is
   `CNAME install -> christianrowlands.github.io`, DNS only (gray cloud):
   GitHub cannot issue the certificate through the Cloudflare proxy.
6. **Optional variable.** `NS_FIRMWARE_MIN_VERSION` (Settings > Secrets and
   variables > Actions > Variables) sets `min_version` in the manifest, the
   oldest release the app still installs. Leave it unset for `0.0.0`.

Nothing else is needed: the release step uses the workflow's own
`GITHUB_TOKEN`.

## Making a release

1. Set `PROJECT_VER` in `firmware/CMakeLists.txt` to the new version, commit,
   and merge it to `main`.
2. Tag the commit on `main` (pre-releases too) with the same version and a
   leading `v`, then push the tag:

   ```sh
   git fetch origin
   git tag v0.2.0 origin/main
   git push origin v0.2.0
   ```

3. When the builds pass, approve the `release` deployment in the run's page
   (One-time setup, step 3, says what to check first).

The workflow refuses a tag on a commit that is not on `main`, so tag only
after the merge; a tag pushed before its squash merge lands fails and must be
deleted and pushed again on the merged commit. It also refuses a tag that does
not match `PROJECT_VER`. A version with a pre-release part (`v0.2.0-beta.1`)
is published as a GitHub pre-release and does not update the web installer.
The app looks for updates in the latest full release.

### The first dual-signed release

App builds that check ML-DSA-87 refuse a manifest whose `.mldsa87.sig` is
missing, fails to download or fails to verify, with no Ed25519-only fallback
(`release-manifest.md`, "What the app checks", step 2). They read the
manifest from `releases/latest`, so before any of those builds ships
(TestFlight, Play testing tracks or production):

1. Add the `NS_FIRMWARE_MLDSA_SIGNING_KEY` secret to the `release`
   environment (One-time setup, step 2).
2. Publish a full release (no pre-release part) with a new `PROJECT_VER`.
3. Check that it is the latest release and has the new file:

   ```sh
   base=https://github.com/christianrowlands/network-survey-esp32
   curl -sIL "$base/releases/latest/download/firmware-manifest.json.mldsa87.sig"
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
`scripts/sign_release.py`, and give it its own `BoardModel` value in
`proto/ns_board.proto` and a matching `NS_BOARD_MODEL` default in
`firmware/components/board/Kconfig`: the image's board marker carries that
value, and `sign_release.py` refuses an image whose marker does not match
(`release-manifest.md`, "Board marker"). The release workflow stops if a board
it built has no signed image.
