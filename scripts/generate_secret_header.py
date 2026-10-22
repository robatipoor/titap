#!/usr/bin/env python3
"""
PlatformIO pre-build hook: generate lib/secret/secret.h from a TOTP secret.

The firmware (src/main.cpp) does NOT contain a Base32 decoder: it #includes
the pre-decoded raw key bytes from lib/secret/secret.h instead. This file is
the single place that turns a human-readable secret into those bytes, so a
mis-typed secret can never silently ship to hardware.

It is registered as a PlatformIO pre-build hook on the envs that #include
"secret.h" (`extra_scripts = pre:scripts/generate_secret_header.py` on [env:firmware] and
[env:test]). Every `pio run` / `pio test` regenerates the header before the
compiler needs it. There is deliberately NO standalone CLI any more — header
generation is automatic, so you configure the secret once and never think
about the header again.

How the secret is resolved (highest precedence first), per env:

  [env:firmware]  1. $TITAP_TOTP_SECRET  environment variable
                  2. TITAP_TOTP_SECRET=  in the gitignored project .env
                  3. (nothing)           -> abort build, remove any stale header.
     The firmware env has NO built-in default key: if you never configure a
     secret, the hook aborts the build and removes any stale header, so
     the firmware cannot compile or flash until a real secret exists. An invalid configured secret aborts the build (env.Exit(1)).

  [env:test]      Always a fixed built-in test vector (ignores .env and the
     env var). test/test_secret/test_secret.cpp asserts reference TOTP codes
     that are only valid for that vector, so `pio test` stays deterministic
     and needs zero configuration. That vector is never used by the firmware
     env.

Under both branches the decoded bytes are round-trip verified against the
input before anything is written. Status/warnings go to *stderr*: `pio test`
may run its build stage silent, and warnings matter most on the
`pio run -e firmware -t upload` flash path.

Note: SConscripts are exec'd without `__file__`, so the hook takes the project
root from the $PROJECT_DIR construction variable rather than this file's path.
"""

import base64
import os
import re
import sys
from pathlib import Path
from urllib.parse import parse_qs, unquote, urlparse

# The fixed key the [env:test] suite compiles. It is a RANDOM 16-byte key,
# generated once with scripts/generate_random_secret.py — deliberately not a
# published RFC 6238 sample, so it cannot be mistaken for (or collide with) a
# real account's secret. It is an INTERNAL TEST VECTOR only: the firmware env
# never falls back to it, so it can never end up flashed to a device.
#
# test/test_secret/test_secret.cpp asserts the reference TOTP codes computed
# for these exact bytes, so NEVER change this value without regenerating that
# file's `cases[]` table (see its header comment for how).
TEST_VECTOR_SECRET = "V7UJSGMIQX2BXZFJXCOGFSCDMY"

# Environment-variable / .env key the build hook reads.
ENV_KEY = "TITAP_TOTP_SECRET"

# Hard limit on decoded key length: sha1.cpp's sha1_hmac supports keys up to
# one SHA-1 block (64 bytes) without pre-hashing. A longer secret would be
# silently truncated there and produce codes no authenticator accepts, so we
# reject it here instead of letting it ship.
MAX_KEY_BYTES = 64

# Base32 alphabet (RFC 4648): A-Z plus 2-7. The look-alike DIGITS 0, 1 and 8
# are not in it (typos for O, I, B/H) and are caught below with hints. O, I
# and L are valid LETTERS. Input is upper-cased before the check, so a
# lowercase 'l' — a common typo for the digit 1 — is read as the valid letter
# L and cannot be told apart from an intended L.
COMMON_TYPOS = {
    "0": "O (zero is not in the Base32 alphabet)",
    "1": "I (one is not in the Base32 alphabet)",
    "8": "B or H? (eight is not in the Base32 alphabet)",
}


def extract_secret(arg):
    """Return the bare Base32 secret from a bare string or an otpauth URI.

    Raises ValueError (not SystemExit) so the function is safe to reuse — the
    build hook translates that into its own error handling.
    """
    if arg.lower().startswith("otpauth://") or "secret=" in arg:
        parsed = urlparse(arg)
        params = parse_qs(parsed.query)
        if "secret" not in params or not params["secret"][0]:
            raise ValueError(
                "No 'secret=' parameter found in the otpauth:// URL.\n"
                "Expected something like: otpauth://totp/...?...secret=XXXX..."
            )
        return unquote(params["secret"][0])
    return arg


def decode_secret_to_bytes(secret_text):
    """Validate a Base32/otpauth secret and return the raw key bytes.

    Raises ValueError with a human-readable reason on any problem (bad
    alphabet, empty, undecodable, round-trip mismatch, or longer than the
    64-byte HMAC block limit). Does NOT reject keys shorter than 20 bytes —
    the built-in test vector is 16 bytes on purpose.
    """
    secret = extract_secret(secret_text)
    clean = re.sub(r"[\s\-_=]", "", secret).upper()

    # Strict alphabet check with helpful typo hints.
    bad = [c for c in clean if not re.match(r"[A-Z2-7]", c)]
    if bad:
        hints = "\n".join(
            f"    '{c}' -> {COMMON_TYPOS[c]}" for c in dict.fromkeys(bad) if c in COMMON_TYPOS
        )
        msg = f"Invalid Base32 character(s): {', '.join(bad)}"
        if hints:
            msg += "\nLikely typos:\n" + hints
        raise ValueError(msg)
    if not clean:
        raise ValueError("Empty secret.")

    # Pad to a multiple of 8 so base64.b32decode is happy.
    padded = clean + ("=" * ((-len(clean)) % 8))
    try:
        raw = base64.b32decode(padded)
    except Exception as e:
        raise ValueError(f"Error decoding Base32: {e}")

    # Self-verify: re-encoding the bytes must reproduce the input exactly.
    if base64.b32encode(raw).decode().rstrip("=") != clean:
        raise ValueError(
            "Internal error: round-trip re-encode does not match your input.\n"
            "The secret may contain trailing non-zero padding bits."
        )

    if len(raw) > MAX_KEY_BYTES:
        raise ValueError(
            f"Secret decodes to {len(raw)} bytes — the firmware HMAC only "
            f"supports keys up to {MAX_KEY_BYTES} bytes (one SHA-1 block). "
            "TOTP keys are normally 20 bytes; use a shorter secret."
        )
    return raw


def render_header(raw, source_note=""):
    """Build the C header text for a raw key.

    source_note, if given, is added to the banner comment (it should describe
    where the secret came from, never echo the secret itself). The header is
    AVR/host dual-safe: PROGMEM on AVR (key stays out of the 512 B SRAM),
    plain RAM on the host so native tests can hash the real bytes.
    """
    lines = [
        "/* AUTOGENERATED by generate_secret_header.py — do not edit by hand.",
    ]
    if source_note:
        lines.append(f" * {source_note}")
    lines += [
        " */",
        "#ifndef TOTP_SECRET_H",
        "#define TOTP_SECRET_H",
        "",
        "#include <stdint.h>",
        "",
        "/* Flash on AVR (0 bytes of SRAM), plain RAM on the host so native",
        " * tests can #include this same header and hash the real key. */",
        "#ifdef __AVR__",
        "#include <avr/pgmspace.h>",
        "#define TOTP_SECRET_PROGMEM PROGMEM",
        "#else",
        "#define TOTP_SECRET_PROGMEM",
        "#endif",
        "",
        f"/* {len(raw)} raw key bytes. */",
        "static const uint8_t TOTP_SECRET_RAW[] TOTP_SECRET_PROGMEM = {",
    ]
    for i in range(0, len(raw), 8):
        chunk = ", ".join(f"0x{b:02X}" for b in raw[i:i + 8])
        lines.append("    " + chunk + ("," if i + 8 < len(raw) else ""))
    lines += [
        "};",
        "",
        f"#define TOTP_SECRET_LEN {len(raw)}",
        "",
        "#endif /* TOTP_SECRET_H */",
        "",
    ]
    return "\n".join(lines)


def write_header_if_changed(text, out_path):
    """Write the header only if its content differs from what is on disk.

    Returning without touching the file keeps its mtime stable, so an
    unchanged secret does not trigger a rebuild of every translation unit that
    #includes it. Returns True if the file was (re)written.
    """
    out_path = Path(out_path)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    data = text.encode("utf-8")
    if out_path.exists() and out_path.read_bytes() == data:
        return False
    out_path.write_bytes(data)
    return True


def parse_dotenv(path):
    """Read KEY=value pairs from a .env file (last occurrence wins).

    Hand-rolled on purpose: python-dotenv is not guaranteed in PlatformIO's
    bundled interpreter. Supports an optional `export ` prefix, strips
    surrounding matching quotes, ignores blank lines and full-line '#'
    comments. Splits on the FIRST '=' only, so Base32 '=' padding or a
    'secret=...' query inside an otpauth URL is preserved in the value.
    CRLF is neutralised by strip() / read_text's universal newlines.
    """
    out = {}
    try:
        lines = Path(path).read_text(encoding="utf-8").splitlines()
    except (OSError, UnicodeDecodeError):
        return out
    for line in lines:
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        if line.startswith("export "):
            line = line[len("export "):].lstrip()
        if "=" not in line:
            continue
        key, value = line.split("=", 1)
        key = key.strip()
        value = value.strip()
        if len(value) >= 2 and value[0] == value[-1] and value[0] in "\"'":
            value = value[1:-1].strip()
        if key and value:
            out[key] = value
    return out


def resolve_secret(env_name, project_dir):
    """Return (secret_text, source_label, is_user_secret) for a build env.

    secret_text is None when the env genuinely has no secret configured. Only
    the firmware env can reach that state — the test env always resolves to
    its fixed built-in vector.
    """
    if env_name == "test":
        # test_secret.cpp's reference codes are only valid for this vector.
        return TEST_VECTOR_SECRET, "built-in test vector", False

    raw = os.environ.get(ENV_KEY, "").strip()
    if raw:
        return raw, f"environment variable {ENV_KEY}", True

    dotenv_val = parse_dotenv(project_dir / ".env").get(ENV_KEY, "")
    if dotenv_val:
        return dotenv_val, f".env ({ENV_KEY})", True

    # No fallback: the firmware must never silently compile a key the user did
    # not explicitly provide.
    return None, "not set", False


def _remove_stale_header(out_path):
    """Delete a leftover generated header so it can't be silently reused."""
    try:
        out_path.unlink()
    except FileNotFoundError:
        return False
    except OSError:
        return False
    return True


def generate_hook(env):
    """PlatformIO pre-build hook body (extra_scripts = pre:scripts/generate_secret_header.py)."""
    project_dir = Path(env.subst("$PROJECT_DIR"))
    env_name = env.subst("$PIOENV")
    secret, label, is_user = resolve_secret(env_name, project_dir)
    out = project_dir / "lib" / "secret" / "secret.h"
    rel = out.relative_to(project_dir)

    if secret is None:
        # No secret configured (firmware env). Abort and generate nothing; if a
        # stale header exists — e.g. the test env left its public vector here,
        # or a removed .env left an old key — delete it so this build cannot
        # silently compile a key the user did not configure right now.
        removed = " (removed stale header so it cannot be flashed)" \
            if _remove_stale_header(out) else ""
        sys.stderr.write(
            f"[generate_secret_header] WARNING: {ENV_KEY} is not set and no .env was "
            f"found, so no {rel} was generated.{removed}\n")
        sys.stderr.write(
            f"[generate_secret_header] The firmware cannot compile until a secret "
            f"exists. Configure one once with:\n"
            f"    cp .env.example .env\n"
            f"    # edit .env: {ENV_KEY}=\"<your Base32 secret or otpauth URL>\"\n"
            f"    pio run -e firmware -t upload\n")
        # Abort the build itself, even if removing a stale header failed or
        # a previously compiled firmware image is available.
        env.Exit(1)
        return

    try:
        raw = decode_secret_to_bytes(secret)
    except ValueError as e:
        # An invalid configured secret must abort loudly — never fall through
        # and flash a key the user did not choose.
        sys.stderr.write(f"[generate_secret_header] invalid {ENV_KEY}: {e}\n")
        env.Exit(1)
        return

    if is_user and len(raw) != 20:
        sys.stderr.write(
            f"[generate_secret_header] note: {len(raw)}-byte key "
            "(not the standard 20-byte / 160-bit TOTP key)\n")

    # Banner comment (never echoes the secret itself).
    if is_user:
        banner = f"Source: {label}"
    else:
        banner = ("Built-in test vector (NOT an account secret). Only the "
                  "`test` env ever compiles this key - never firmware.")

    wrote = write_header_if_changed(render_header(raw, source_note=banner), out)
    action = "wrote" if wrote else "up to date"

    if is_user:
        sys.stderr.write(
            f"[generate_secret_header] {action}: key from {label} "
            f"({len(raw)} bytes) -> {rel}\n")
    else:
        sys.stderr.write(
            f"[generate_secret_header] {action}: test env uses its built-in test "
            f"vector ({len(raw)} bytes) -> {rel}\n")


# PlatformIO runs this file through SCons (extra_scripts = pre:...), which
# execs it with Import() injected and no __file__ — hence $PROJECT_DIR above.
# It is never imported as a module, so run it by hand and you get a NameError:
# header generation only ever happens as part of a build.
Import("env")  # noqa: F821 — injected by SCons; binds the module-global env
generate_hook(env)  # noqa: F821
