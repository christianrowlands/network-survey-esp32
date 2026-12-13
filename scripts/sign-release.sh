#!/usr/bin/env bash
# Signs the OTA app images built by build-all-targets.sh with both keys of one
# pair, Ed25519 and ML-DSA-87, and writes dist/release/: the images,
# firmware-manifest.json, and for each of these a .sig (Ed25519) and a
# .mldsa87.sig (ML-DSA-87) file (format: docs/release-manifest.md).
#
# Keys (never commit them). Both are always required:
#   NS_SIGNING_KEY             Ed25519: PEM text, or base64 of the raw 32-byte seed (CI secret)
#   NS_SIGNING_KEY_FILE        path to a file holding either of those (local testing)
#   NS_MLDSA_SIGNING_KEY       ML-DSA-87: base64 of the 32-byte seed (CI secret)
#   NS_MLDSA_SIGNING_KEY_FILE  path to a file holding that (local testing)
#
# Usage: scripts/sign-release.sh [--min-version V] [--base-url URL] [--dist DIR] [--out DIR]
#                                [--public-key FILE --mldsa-public-key FILE] [--allow-unmarked]
#        scripts/sign-release.sh --verify DIR --public-key FILE --mldsa-public-key FILE
# The public keys check the result against one pair, for example
# scripts/keys/dev-signing-key.pub and scripts/keys/dev-mldsa87-signing-key.pub
# (DEV, test only). Every image must carry the board marker of the board it
# is signed for (docs/release-manifest.md, "Board marker"); --allow-unmarked
# is for synthetic test images only.
#
# Needs Python 3 with `cryptography` 51.0 or later (ML-DSA). The script uses
# NS_SIGN_PYTHON when set, otherwise the first of the ESP-IDF Python and
# python3 that has it. To set one up, see scripts/requirements-sign.txt.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"

# True when Python $1 can sign with ML-DSA-87 (the module exists and the
# OpenSSL it was built with supports the algorithm).
can_sign() {
  "$1" -c "from cryptography.hazmat.primitives.asymmetric import mldsa; mldsa.MLDSA87PrivateKey.generate()" \
    > /dev/null 2>&1
}

no_python() {
  cat >&2 <<'EOF'
sign-release: no Python with ML-DSA support (cryptography 51.0 or later) found.
Create a venv for signing from the repository root and point NS_SIGN_PYTHON at it:
  python3 -m venv .venv-sign
  .venv-sign/bin/pip install --require-hashes -r scripts/requirements-sign.txt
  export NS_SIGN_PYTHON="$PWD/.venv-sign/bin/python"
EOF
  exit 1
}

if [ -n "${NS_SIGN_PYTHON:-}" ]; then
  PY="$NS_SIGN_PYTHON"
  can_sign "$PY" || {
    echo "sign-release: NS_SIGN_PYTHON ($PY) cannot sign with ML-DSA-87" >&2
    no_python
  }
else
  PY=""
  candidates=()
  if [ -n "${IDF_PYTHON_ENV_PATH:-}" ]; then
    candidates+=("$IDF_PYTHON_ENV_PATH/bin/python")
  fi
  candidates+=(python3)
  for candidate in "${candidates[@]}"; do
    if can_sign "$candidate"; then
      PY="$candidate"
      break
    fi
  done
  [ -n "$PY" ] || no_python
fi
exec "$PY" "$ROOT/scripts/sign_release.py" "$@"
