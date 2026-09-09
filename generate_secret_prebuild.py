#!/usr/bin/env python3
"""
PlatformIO extra script to generate lib/Secret/secret.h before build.

This script imports generate_secret.py and runs it automatically during
the PlatformIO build process.

Usage (choose one):
    1. Set environment variable:
       export TOTP_SECRET="JBSWY3DPEHPK3PXP"
       or: export TOTP_SECRET="otpauth://totp/Example?secret=JBSWY3DPEHPK3PXP"

    2. Add custom option in platformio.ini under [env:firmware]:
       [env:firmware]
       custom_totp_secret = JBSWY3DPEHPK3PXP
       or: custom_totp_secret = otpauth://totp/Example?secret=JBSWY3DPEHPK3PXP

The script checks for the secret in this order:
    1. Environment variable TOTP_SECRET
    2. Custom option custom_totp_secret in platformio.ini
    3. If not found, skips generation (assumes secret.h already exists)
"""

import os
import sys
from pathlib import Path

# Import the generate_secret module logic
sys.path.insert(0, str(Path(__file__).parent))
from generate_secret import extract_secret, generate_secret_header


def before_build(env):
    """PlatformIO callback executed before building."""
    # Check for TOTP_SECRET in environment first
    secret = os.environ.get("TOTP_SECRET")

    # If not in env, check custom option from platformio.ini
    if not secret:
        secret = env.GetProjectOption("custom_totp_secret", None)

    if not secret:
        print("[generate_secret.py] Warning: TOTP_SECRET not set.")
        print("[generate_secret.py] Skipping secret.h generation.")
        print("[generate_secret.py] Set it with one of:")
        print("[generate_secret.py]   - export TOTP_SECRET='<your_secret_or_url>'")
        print("[generate_secret.py]   - Add 'custom_totp_secret = <secret>' to [env:firmware] in platformio.ini")
        return

    print(f"[generate_secret.py] Generating secret.h...")
    
    # Extract secret if it's a URL
    try:
        clean_secret = extract_secret(secret)
        if not generate_secret_header(clean_secret):
            raise SystemExit("Failed to generate secret.h")
    except Exception as e:
        print(f"[generate_secret.py] Error: {e}", file=sys.stderr)
        raise


# This code runs when PlatformIO loads the script during build.
# The Import() function and env object are provided by PlatformIO's SCons environment.
# When run standalone (not via pio), this block is skipped.
try:
    Import("env")  # noqa: F821 - Import is provided by PlatformIO/SCons
    env.AddPreAction("buildprog", before_build)
except NameError:
    # Running standalone, not via PlatformIO - nothing to register
    pass
