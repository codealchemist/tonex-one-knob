# PlatformIO pre-script for the hub build (the board with no screen): reads
# the fixed Bluetooth pairing code from .env (git-ignored, see .env.example)
# and passes it to the firmware as KNOB_PAIRING_CODE.
#
# The build stops when the code is missing or weak: a hub with no screen has
# no other way to show a code, and a silent fallback would leave it unpairable
# or guessable. The code is never printed.
import os
import re

Import("env")  # noqa: F821 (provided by PlatformIO)

ENV_FILE = os.path.join(env.subst("$PROJECT_DIR"), ".env")  # noqa: F821
WEAK = {"123456", "654321", "012345", "123123", "121212", "111222", "000001", "100000"}


def fail(msg):
    raise SystemExit(
        "\n*** Bluetooth pairing code: %s\n"
        "*** Put PAIRING_CODE=<6 digits> in .env (copy .env.example). .env is git-ignored.\n" % msg
    )


def read_code():
    if not os.path.isfile(ENV_FILE):
        fail(".env not found")
    with open(ENV_FILE, encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            key, sep, value = line.partition("=")
            if sep and key.strip() == "PAIRING_CODE":
                return value.strip().strip("'\"")
    fail("PAIRING_CODE missing from .env")


code = read_code()
if not re.fullmatch(r"[0-9]{6}", code):
    fail("PAIRING_CODE must be exactly 6 digits")
if len(set(code)) == 1 or code in WEAK:
    fail("PAIRING_CODE is too easy to guess, pick another")

# Decimal value, so a leading zero can't turn it into an octal literal.
env.Append(CPPDEFINES=[("KNOB_PAIRING_CODE", str(int(code)))])  # noqa: F821
print("Bluetooth pairing code: fixed code from .env")
