# badge-desk-console-firmware

Firmware for the BadgePirates desk console badge — the little ESP32-S3 badge
that sits on a stand and shows "cards" (clock, weather, a Home Assistant
light toggle, stock tickers, a game score, agent status, ...). The badge
itself is a dumb renderer: it stores and displays whatever cards it's given
and does nothing else. All the credentials and provider-specific polling
live in the companion desktop app,
[badge-console-host](https://github.com/BadgePiratesLLC/badge-console-host),
which pushes cards to the badge over the local network. See that repo for a
product photo and the buyer-facing install instructions.

This repo is a split of `BadgePiratesLLC/QACode_27` (private monorepo) into
its own public repo — Nexus 1d01c372, Desk Console public release gate G1.
QACode_27 also carries the shared QA conference-badge self-test firmware and
unrelated CC13/CC15/other proprietary hardware work that has no business in
a public maker release; this repo keeps only the desk console firmware
(`src/Console`) and the shared OTA/signing code it links against
(`src/QA/ota.cpp`, `ntp_sync.cpp`, `WiFi_Settings.cpp`). History before the
split lives in QACode_27 and was not carried over — this repo starts fresh.

## Hardware

ESP32-S3-WROOM-1-N16R2 (16MB flash, 2MB quad PSRAM), ILI9341 240x320 touch
TFT (FT6336U touch controller), same board as the BadgePirates CC15 QA
badge — `boards/bp_cc15_n16r2.json` and `lib/BadgeHAL` describe and drive it.

## Build

```
pip install platformio   # if you don't already have it
pio run -e desk_console
```

Flash with `pio run -e desk_console -t upload`, and push the SPIFFS data
partition (serves `GET /layout`) with `pio run -e desk_console -t uploadfs`.

## OTA

The desk console publishes/updates under its own S3 namespace,
`s3://bpotaupdates/DESK-N16R2/` (`BADGE_CODE_NAME_OVERRIDE` in
`platformio.ini` / `include/Hardware/BadgeVersion.h`), separate from
QACode_27's `QA-N16R2` conference-badge line — a desk console build can
never be offered to a real QA badge as an "update", or vice versa.

Every downloaded image is verified on-device against an ECDSA P-256
signature (`src/QA/ota.cpp`, public key in `include/QA/ota_pubkey.h`) before
the new boot partition is allowed to activate; `tools/sign_firmware.py`
produces that signature at release time from a private key that is **not**
in this repo (see that script's header). See `CHANGELOG.md` for the release
process and `.github/workflows/upload_firmware.yml` for the tag-triggered
build+sign+publish pipeline.

## License

MIT — see `LICENSE`. Copyright Badge Pirates LLC.
