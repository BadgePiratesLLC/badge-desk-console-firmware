"""Emit the OTA manifest for this firmware line.

Reads BADGE_VERSION from include/Hardware/BadgeVersion.h and writes the packed
integer form the OTA client expects (1.1.1 -> 111) into the build directory.

This script used to grep include/QA/ota.hpp for `#define VERSION (\\d+)`. That
define moved to BadgeVersion.h when QACode_27 split off from BasicCodeForQA, so
the regex stopped matching -- and the script printed "VERSION not found",
wrote nothing, and **exited 0**. CI stayed green while OTA publishing silently
did nothing for eight months. Every failure path below therefore exits non-zero.
"""

import os
import re
import sys

VERSION_HEADER = "include/Hardware/BadgeVersion.h"

# platformio.ini gives some envs their own BADGE_CODE_NAME via a
# BADGE_CODE_NAME_OVERRIDE build flag (a compile-time -D, not a #define this
# script's regex can see). Left unhandled, read_define() below would silently
# fall through to the header's literal `#define BADGE_CODE_NAME "QA-N16R2"`
# for ANY env, including desk_console -- publishing a desk-console build
# under the real QA badge line's namespace and offering it to conference
# badges as an "update". That is the exact collision BadgeVersion.h's own
# comment says BADGE_CODE_NAME_OVERRIDE exists to prevent (Nexus 71d79183).
# Known override envs are listed explicitly instead of inferred.
CODE_NAME_OVERRIDES = {
    "desk_console": "DESK-N16R2",
}


def fail(message):
    print(f"ERROR: {message}", file=sys.stderr)
    sys.exit(1)


def read_define(content, name):
    match = re.search(rf'#define\s+{name}\s+"([^"]+)"', content)
    if not match:
        fail(f"{name} not found in {VERSION_HEADER}")
    return match.group(1)


def pack(version):
    """1.1.1 -> 111.

    The client decodes with major=v//100, minor=(v//10)%10, patch=v%10, so every
    component below major is capped at 9. Refuse to emit a version this encoding
    cannot round-trip rather than publish a manifest that silently decodes to a
    different version than the one we built.
    """
    parts = version.split(".")
    if len(parts) != 3:
        fail(f"BADGE_VERSION {version!r} is not major.minor.patch")
    try:
        major, minor, patch = (int(p) for p in parts)
    except ValueError:
        fail(f"BADGE_VERSION {version!r} has non-numeric components")
    for label, value in (("minor", minor), ("patch", patch)):
        if value > 9:
            fail(
                f"BADGE_VERSION {version!r}: {label}={value} cannot be encoded. "
                "The packed-integer manifest caps minor and patch at 9. Bump the "
                "next component up, or migrate the manifest format."
            )
    if major > 99:
        fail(f"BADGE_VERSION {version!r}: major={major} exceeds the packed format")
    return major * 100 + minor * 10 + patch


def main():
    env = sys.argv[1] if len(sys.argv) > 1 else "desk_console"
    build_dir = os.path.join(".pio", "build", env)
    version_file = os.path.join(build_dir, "version")

    if not os.path.exists(VERSION_HEADER):
        fail(f"{VERSION_HEADER} does not exist")

    with open(VERSION_HEADER) as handle:
        content = handle.read()

    version = read_define(content, "BADGE_VERSION")
    code_name = CODE_NAME_OVERRIDES.get(env) or read_define(content, "BADGE_CODE_NAME")
    packed = pack(version)

    os.makedirs(build_dir, exist_ok=True)
    with open(version_file, "w") as handle:
        handle.write(str(packed))

    print(f"BADGE_VERSION={version}  BADGE_CODE_NAME={code_name}  packed={packed}")
    print(f"Wrote {packed} to {version_file}")

    # Hand the code name to the workflow so publishing targets this firmware
    # line's own prefix and cannot overwrite another line's image.
    github_output = os.environ.get("GITHUB_OUTPUT")
    if github_output:
        with open(github_output, "a") as handle:
            handle.write(f"code_name={code_name}\n")
            handle.write(f"version={packed}\n")


if __name__ == "__main__":
    main()
