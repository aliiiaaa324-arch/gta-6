#!/usr/bin/env python3
"""Writes ios/App/UI/DevCode.inc: the salted, slow hash of the code that switches the app's developer options on.

The code itself is never written to a file: it is printed once, for the person who runs this, and only its PBKDF2-HMAC-SHA-256 hash
(with a random salt) goes into the source. Reading the repository or the app does not give the code away.

  make_developer_code.py                  a new random code (10 characters), printed once; the hash is written
  make_developer_code.py --code ABCDE-FGHJK   the hash of a code you chose (printed back so you can see what was taken)
  make_developer_code.py --out PATH       write somewhere else (the tests do)

The code is compared in one form (ios/App/DevCode.h, normalise): upper case, only letters and digits.
"""
import argparse
import hashlib
import os
import re
import secrets
import sys

# No I, O, 0 or 1: a code read off a screen and typed on a phone must not depend on telling those apart.
ALPHABET = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789"
CODE_LENGTH = 10
ROUNDS = 500_000  # about half a second on a phone's CPU per guess
DEFAULT_OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "ios", "App", "UI", "DevCode.inc")


def normalise(text):
    return re.sub(r"[^A-Z0-9]", "", text.upper())


def new_code():
    raw = "".join(secrets.choice(ALPHABET) for _ in range(CODE_LENGTH))
    return raw[: CODE_LENGTH // 2] + "-" + raw[CODE_LENGTH // 2 :]


def derive(code, salt, rounds):
    return hashlib.pbkdf2_hmac("sha256", normalise(code).encode("ascii"), salt, rounds)


def _array(name, data):
    lines = []
    for i in range(0, len(data), 12):
        lines.append("    " + ", ".join("0x%02x" % b for b in data[i : i + 12]) + ",")
    return "static const uint8_t %s[%d] = {\n%s\n};\n" % (name, len(data), "\n".join(lines))


def render(salt, rounds, digest):
    return (
        "// Written by tools/ios/make_developer_code.py: the salted PBKDF2-HMAC-SHA-256 hash of the code that switches developer options on\n"
        "// (UI/DeveloperMode.mm). The code is not in the repository and cannot be read from this.\n"
        "static const uint32_t kDevCodeRounds = %d;\n" % rounds + _array("kDevCodeSalt", salt) + _array("kDevCodeHash", digest)
    )


def write_inc(path, code, salt=None, rounds=ROUNDS):
    salt = salt if salt is not None else secrets.token_bytes(16)
    text = render(salt, rounds, derive(code, salt, rounds))
    with open(path, "w", encoding="ascii", newline="\n") as f:
        f.write(text)
    return text


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--code", help="use this code instead of a random one")
    ap.add_argument("--out", default=DEFAULT_OUT, help="the .inc to write")
    ap.add_argument("--rounds", type=int, default=ROUNDS)
    args = ap.parse_args(argv[1:])
    code = args.code or new_code()
    if len(normalise(code)) < 8:
        print("the code needs at least 8 letters or digits", file=sys.stderr)
        return 2
    write_inc(args.out, code, rounds=args.rounds)
    print(code)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
