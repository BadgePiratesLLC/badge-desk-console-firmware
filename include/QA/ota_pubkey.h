#pragma once

#include <stddef.h>
#include <stdint.h>

// OTA firmware signing public key (Nexus 4ad13f5e, from Mudge's pre-publish
// security review 2bbb7780). ota.cpp verifies every downloaded firmware.bin
// against a detached ECDSA signature (firmware.bin.sig, same S3 prefix)
// using this key before Update.end() is allowed to activate the new boot
// partition - see otaVerifySignature() in ota.cpp.
//
// This is ECDSA P-256 (secp256r1), SHA-256 digest, DER-encoded signature.
// DER SubjectPublicKeyInfo, generated with:
//   openssl ecparam -name prime256v1 -genkey -noout -out ota_signing_private.pem
//   openssl ec -in ota_signing_private.pem -pubout -outform DER -out ota_signing_public.der
//
// The matching PRIVATE key is NOT in this repo. It lives in the skippy-secret
// store as "badge_ota_signing_key" (private_key_pem field). tools/sign_firmware.py
// uses it at release time to produce firmware.bin.sig; CI needs it wired in as
// an encrypted secret before an automated release pipeline can sign a build -
// see that secret's "notes" field for the exact rotation procedure. Until that
// wiring lands, signing is a manual release step Kevin runs locally.
static const uint8_t OTA_SIGNING_PUBLIC_KEY_DER[] = {
    0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02,
    0x01, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x03, 0x01, 0x07, 0x03,
    0x42, 0x00, 0x04, 0x16, 0xb1, 0x25, 0xcf, 0xeb, 0x89, 0x53, 0xea, 0x8e,
    0x21, 0x0a, 0x63, 0x21, 0x98, 0x8f, 0xe7, 0xaa, 0x64, 0x0d, 0x2a, 0xc3,
    0x66, 0xf6, 0x81, 0xf3, 0x80, 0x8a, 0x76, 0x10, 0x93, 0xda, 0x28, 0x0e,
    0xc3, 0xa8, 0x52, 0x60, 0x1b, 0xfa, 0x80, 0x67, 0xdc, 0x36, 0xa2, 0xa5,
    0x2e, 0x88, 0x91, 0x55, 0xa5, 0x6e, 0x93, 0xcb, 0xa9, 0x38, 0xd2, 0xb7,
    0x0c, 0xd5, 0x18, 0xec, 0x27, 0xe2, 0xf3,
};
static const size_t OTA_SIGNING_PUBLIC_KEY_DER_LEN = sizeof(OTA_SIGNING_PUBLIC_KEY_DER);
