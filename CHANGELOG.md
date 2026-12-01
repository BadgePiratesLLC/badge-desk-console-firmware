# Changelog

All notable changes to the desk console firmware.

Format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/).
Versioning is [semantic](https://semver.org/), with one hard constraint:

> **The OTA manifest encodes the version as a packed integer** — `1.1.1` becomes
> `111`, decoded by the client as `major = v/100`, `minor = (v/10)%10`,
> `patch = v%10`. **Minor and patch therefore cannot exceed 9.** `write_version.py`
> refuses to build a release the format cannot round-trip rather than publish a
> manifest that decodes to a different version than the one built.

## Release process

1. Update `BADGE_VERSION` in `include/Hardware/BadgeVersion.h`.
2. Add an entry here under a new version heading.
3. Merge to `main` — CI builds and verifies, but **does not publish**.
4. Tag the release: `git tag v2.5.0 && git push origin v2.5.0`.
   **The tag is what publishes to S3.** Publishing is a deliberate act, not a
   side effect of merging.
5. Firmware lands at `s3://bpotaupdates/DESK-N16R2/`.

---

## [2.5.0] — 2026-12-01

This repo is a split of `BadgePiratesLLC/QACode_27` (private monorepo) into
its own public repo — Nexus 1d01c372, Desk Console public release gate G1.
QACode_27 also carries the shared QA conference-badge self-test firmware and
unrelated CC13/CC15/other proprietary hardware work; this repo keeps only the
desk console firmware (`src/Console`) and the shared OTA/signing code it
links against (`src/QA/ota.cpp`, `ntp_sync.cpp`, `WiFi_Settings.cpp`).

Version number continues from QACode_27's shared counter (desk console was
at `2.5.0`/`250` there at the moment of the split) rather than resetting to
`1.0.0`, so a badge already in the field on `2.4.x`/`2.5.x` firmware still
sees this repo's future OTA publishes as newer, not older. History before
this point lives in QACode_27; it is not carried over here.

No functional changes in this release — file move only.
