#!/usr/bin/env python3
"""Sign a built firmware.bin for OTA (Nexus 4ad13f5e).

ota.cpp refuses to activate a downloaded image unless this signature
verifies against the public key embedded in include/QA/ota_pubkey.h
(OTA_SIGNING_PUBLIC_KEY_DER). Run this at release time, after the binary
is final, then upload both files to the same S3 prefix:

    s3://bpotaupdates/<BADGE_CODE_NAME>/firmware.bin
    s3://bpotaupdates/<BADGE_CODE_NAME>/firmware.bin.sig

Usage:
    python3 tools/sign_firmware.py path/to/firmware.bin [-o firmware.bin.sig]

The private key is read from the OTA_SIGNING_PRIVATE_KEY_PEM env var (set
this from the skippy-secret entry "badge_ota_signing_key", field
private_key_pem). Signing is off CI by decision (agent-repo Nexus 6364bfce):
never add this as a GitHub Actions secret. It is never written to disk by
this script and must never be committed to this repo.

Needs: openssl on PATH. No third-party Python packages.
"""
import argparse
import os
import re
import subprocess
import sys
import tempfile

_REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
_OTA_PUBKEY_HEADER = os.path.join(_REPO_ROOT, "include", "QA", "ota_pubkey.h")


def read_embedded_pubkey_der(header_path: str) -> bytes:
    """Extract OTA_SIGNING_PUBLIC_KEY_DER's byte values straight out of the
    C header actually compiled into fielded badges - NOT re-derived from
    whatever private key happened to be used to sign. A self-check that
    re-derives the public key from the signing private key only proves the
    signature matches *that* key, even if it's stale/wrong/rotated and no
    real badge would accept it (Nexus 4ad13f5e QA fail)."""
    with open(header_path, "r") as f:
        text = f.read()
    match = re.search(
        r"OTA_SIGNING_PUBLIC_KEY_DER\[\]\s*=\s*\{([^}]*)\}", text, re.DOTALL
    )
    if not match:
        raise RuntimeError(
            f"could not find OTA_SIGNING_PUBLIC_KEY_DER byte array in {header_path}"
        )
    hex_bytes = re.findall(r"0x([0-9a-fA-F]{2})", match.group(1))
    if not hex_bytes:
        raise RuntimeError(f"OTA_SIGNING_PUBLIC_KEY_DER in {header_path} is empty")
    return bytes(int(b, 16) for b in hex_bytes)


def der_pubkey_to_pem(der_bytes: bytes, out_dir: str) -> str:
    der_path = os.path.join(out_dir, "ota_embedded_public.der")
    pem_path = os.path.join(out_dir, "ota_embedded_public.pem")
    with open(der_path, "wb") as f:
        f.write(der_bytes)
    subprocess.run(
        ["openssl", "pkey", "-pubin", "-inform", "DER", "-in", der_path,
         "-pubout", "-outform", "PEM", "-out", pem_path],
        check=True,
    )
    return pem_path


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", help="path to the built firmware.bin")
    parser.add_argument("-o", "--out", default=None,
                         help="output signature path (default: <firmware>.sig)")
    args = parser.parse_args()

    if not os.path.isfile(args.firmware):
        print(f"error: {args.firmware!r} not found", file=sys.stderr)
        return 1

    key_pem = os.environ.get("OTA_SIGNING_PRIVATE_KEY_PEM")
    if not key_pem:
        print("error: OTA_SIGNING_PRIVATE_KEY_PEM is not set.\n"
              "  Get it with: skippy-secret get badge_ota_signing_key\n"
              "  (field: private_key_pem), then:\n"
              "  export OTA_SIGNING_PRIVATE_KEY_PEM=\"$(...)\"",
              file=sys.stderr)
        return 1

    out_path = args.out or (args.firmware + ".sig")

    # The key only ever touches disk inside a private 0600 temp file for the
    # duration of the openssl call, in a dir openssl can read but nothing
    # else is pointed at - never in the repo, never logged.
    with tempfile.TemporaryDirectory() as tmp:
        key_path = os.path.join(tmp, "ota_signing_private.pem")
        fd = os.open(key_path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
        with os.fdopen(fd, "w") as f:
            f.write(key_pem)

        subprocess.run(
            ["openssl", "dgst", "-sha256", "-sign", key_path,
             "-out", out_path, args.firmware],
            check=True,
        )

    # Verify immediately against the PUBLIC key actually embedded in
    # include/QA/ota_pubkey.h - the key real badges check against - not one
    # re-derived from the private key we just signed with. Re-deriving from
    # the same private key would make this "fail loudly" check tautological:
    # it would report success for any valid keypair, including a
    # stale/wrong/rotated one every fielded badge would reject.
    try:
        embedded_der = read_embedded_pubkey_der(_OTA_PUBKEY_HEADER)
    except (OSError, RuntimeError) as exc:
        print(f"error: could not read embedded public key: {exc}", file=sys.stderr)
        return 1

    with tempfile.TemporaryDirectory() as tmp:
        pub_path = der_pubkey_to_pem(embedded_der, tmp)
        result = subprocess.run(
            ["openssl", "dgst", "-sha256", "-verify", pub_path,
             "-signature", out_path, args.firmware],
        )
        if result.returncode != 0:
            print(
                "error: signature does not verify against the public key embedded "
                f"in {_OTA_PUBKEY_HEADER}.\n"
                "  OTA_SIGNING_PRIVATE_KEY_PEM does not match the key badges check "
                "against - wrong/stale/rotated key. Fielded badges would reject "
                "this signature too.",
                file=sys.stderr,
            )
            return 1

    print(f"Signed {args.firmware} -> {out_path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
