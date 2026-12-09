#!/usr/bin/env bash
# One-command dev-channel OTA publish (Nexus ee185607).
#
# Builds the current checkout, signs it, and publishes it under a MAC-scoped
# "dev" prefix so ONLY the badge with that MAC will ever offer it as an
# update -- every other badge on this firmware line keeps reading the
# untouched production path (s3://bpotaupdates/<CODE_NAME>/) and never
# requests anything under dev/ at all (see otaUrlForChannel() in
# src/QA/ota.cpp and kOtaDevChannelMacs there, which must list the same MAC
# passed here or the badge will ignore this build).
#
# This exists for rapid dev iteration. Real releases are tagged, then signed
# and published off CI with agent-repo ops/desk_console/ota_publish.mjs (the
# tag workflow only builds an unsigned artifact, Nexus 6364bfce). Run this
# locally.
#
# Requires, on whoever runs this (a human with real AWS/signing access --
# agent identities are deliberately read-only on this bucket):
#   - platformio on PATH (`pip install platformio`)
#   - AWS credentials with s3:PutObject on s3://bpotaupdates/<CODE_NAME>/dev/*
#   - OTA_SIGNING_PRIVATE_KEY_PEM exported, e.g.:
#       export OTA_SIGNING_PRIVATE_KEY_PEM="$(skippy-secret get badge_ota_signing_key \
#         | python3 -c 'import json,sys; print(json.load(sys.stdin)["private_key_pem"])')"
#
# Usage:
#   tools/publish_dev_build.sh <device-mac> [pio-env]
#   tools/publish_dev_build.sh F8:5B:1B:BA:50:10
set -euo pipefail

MAC="${1:?usage: $0 <device-mac> [pio-env]}"
ENV_NAME="${2:-desk_console}"

MAC_NO_COLON="$(echo "$MAC" | tr -d ':' | tr '[:lower:]' '[:upper:]')"
if [[ ! "$MAC_NO_COLON" =~ ^[0-9A-F]{12}$ ]]; then
  echo "error: '$MAC' doesn't look like a MAC address (expected AA:BB:CC:DD:EE:FF)" >&2
  exit 1
fi

if [[ -z "${OTA_SIGNING_PRIVATE_KEY_PEM:-}" ]]; then
  echo "error: OTA_SIGNING_PRIVATE_KEY_PEM is not set -- see this script's header." >&2
  exit 1
fi

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$REPO_ROOT"

echo "==> Building $ENV_NAME"
pio run -e "$ENV_NAME"

BUILD_DIR=".pio/build/$ENV_NAME"
FW="$BUILD_DIR/firmware.bin"
[[ -s "$FW" ]] || { echo "error: $FW missing or empty after build" >&2; exit 1; }

echo "==> Writing manifest"
python3 write_version.py "$ENV_NAME"
VERSION_FILE="$BUILD_DIR/version"
[[ -s "$VERSION_FILE" ]] || { echo "error: $VERSION_FILE missing or empty" >&2; exit 1; }

CODE_NAME="$(python3 - "$ENV_NAME" <<'PYEOF'
import re
import sys

overrides = {"desk_console": "DESK-N16R2"}
env = sys.argv[1]
text = open("include/Hardware/BadgeVersion.h").read()
if env in overrides:
    print(overrides[env])
else:
    print(re.search(r'#define\s+BADGE_CODE_NAME\s+"([^"]+)"', text).group(1))
PYEOF
)"

echo "==> Signing"
SIG="$FW.sig"
python3 tools/sign_firmware.py "$FW" -o "$SIG"

SHA256="$(shasum -a 256 "$FW" | awk '{print $1}')"
FW_SIZE="$(stat -f%z "$FW" 2>/dev/null || stat -c%s "$FW")"
BADGE_VERSION="$(python3 -c "
import re
text = open('include/Hardware/BadgeVersion.h').read()
print(re.search(r'#define BADGE_VERSION \"([^\"]+)\"', text).group(1))
")"

PREFIX="s3://bpotaupdates/${CODE_NAME}/dev/${MAC_NO_COLON}"

# Binary and signature before the manifest -- same ordering rationale as
# upload_existing_firmware.yml: a badge polling mid-publish should find an
# old manifest pointing at a new (but already fully verifiable) binary,
# never a new manifest pointing at something incomplete.
echo "==> Publishing to ${PREFIX}/"
aws s3 cp "$FW" "${PREFIX}/firmware.bin"
aws s3 cp "$SIG" "${PREFIX}/firmware.bin.sig"
aws s3 cp "$VERSION_FILE" "${PREFIX}/version"

cat <<SUMMARY

Published dev build for ${MAC} (${CODE_NAME}):
  version   : ${BADGE_VERSION}  (manifest: $(cat "$VERSION_FILE"))
  firmware  : ${FW_SIZE} bytes
  sha256    : ${SHA256}
  s3 prefix : ${PREFIX}/

On the bench badge: the boot-time check or a tap of "Update Now" in the QA
menu will offer this build. The status bar shows "${CODE_NAME}-DEV" on a
dev-channel badge so it's never mistaken for a production unit. No other
badge on this firmware line will ever see this -- they don't request this
MAC-scoped prefix at all.
SUMMARY
