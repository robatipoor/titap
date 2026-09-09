# Automatic TOTP Secret Generation for PlatformIO

This guide explains how to automatically generate `lib/Secret/secret.h` before building your firmware with PlatformIO.

## Overview

The `pre_build_secret.py` script integrates with PlatformIO's build system to automatically decode your TOTP secret (Base32 or otpauth:// URL) and generate the `secret.h` header file before compilation.

## Usage Methods

### Method 1: Environment Variable (Recommended for CI/CD)

Set the `TOTP_SECRET` environment variable before running `pio run`:

```bash
# Using a bare Base32 secret
export TOTP_SECRET="JBSWY3DPEHPK3PXP"
pio run -e firmware -t upload

# Using an otpauth:// URL
export TOTP_SECRET="otpauth://totp/Example:alice?secret=JBSWY3DPEHPK3PXP&issuer=Example"
pio run -e firmware -t upload

# One-liner
TOTP_SECRET="JBSWY3DPEHPK3PXP" pio run -e firmware -t upload
```

### Method 2: Custom Option in platformio.ini

Add a `custom_totp_secret` option to your `[env:firmware]` section in `platformio.ini`:

```ini
[env:firmware]
extends = avr_common
build_src_filter = +<*> -<set_rtc/>
extra_scripts = pre:pre_build_secret.py
custom_totp_secret = JBSWY3DPEHPK3PXP
```

Or with an otpauth:// URL:

```ini
[env:firmware]
extends = avr_common
build_src_filter = +<*> -<set_rtc/>
extra_scripts = pre:pre_build_secret.py
custom_totp_secret = otpauth://totp/Example:alice?secret=JBSWY3DPEHPK3PXP&issuer=Example
```

**⚠️ Security Warning:** Storing secrets in `platformio.ini` is **not recommended** for production, as this file is typically committed to version control. Use environment variables instead.

### Method 3: Manual Generation (Original Method)

You can still use the original manual method:

```bash
python3 decode_secret.py "JBSWY3DPEHPK3PXP"
pio run -e firmware -t upload
```

## Priority Order

The script checks for the secret in this order:

1. **Environment variable** `TOTP_SECRET` (highest priority)
2. **Custom option** `custom_totp_secret` in `platformio.ini`
3. If neither is found, the script skips generation (assumes `secret.h` already exists)

## How It Works

1. When you run `pio run`, PlatformIO loads `pre_build_secret.py` before building
2. The script checks for `TOTP_SECRET` environment variable or `custom_totp_secret` option
3. If found, it calls `decode_secret.py` to:
   - Parse the secret (bare Base32 or extract from otpauth:// URL)
   - Validate the Base32 alphabet (catches common typos like 0/O, 1/I)
   - Decode to raw bytes
   - Round-trip verify the encoding
   - Generate `lib/Secret/secret.h` with the decoded bytes
4. The build continues with the freshly generated header

## Supported Secret Formats

- **Bare Base32**: `JBSWY3DPEHPK3PXP`
- **otpauth:// URL**: `otpauth://totp/Example:alice?secret=JBSWY3DPEHPK3PXP&issuer=Example`

Both formats accept spaces, dashes, underscores, and `=` padding (all ignored).

## Example Workflow

```bash
# 1. Set your secret
export TOTP_SECRET="otpauth://totp/GitHub:your@email.com?secret=JBSWY3DPEHPK3PXP&issuer=GitHub"

# 2. Build and upload
pio run -e firmware -t upload

# 3. The script will output:
# [pre_build_secret.py] Generating secret.h from TOTP_SECRET...
# Wrote /workspace/lib/Secret/secret.h  (20 bytes)
# Rebuild with:  pio run -e firmware -t upload
```

## Files

- `decode_secret.py` - Original secret decoder (standalone usage)
- `pre_build_secret.py` - PlatformIO integration script (auto-run before build)
- `platformio.ini` - Project configuration (includes `extra_scripts` directive)
- `lib/Secret/secret.h` - Generated header file (auto-generated, do not edit)

## Troubleshooting

### "TOTP_SECRET not set" warning

The script didn't find a secret. Set it using one of the methods above.

### "Invalid Base32 character(s)" error

Your secret contains invalid characters. Common issues:
- `0` should be `O`
- `1` should be `I`
- `8` is not valid (should be `B` or `H`)
- Lowercase `l` should be `I`

### Secret length warning

The script notes if your key is not the standard 20 bytes (160 bits). For new secrets, use a 32-character Base32 string that decodes to exactly 20 bytes.

## Security Best Practices

1. **Use environment variables** in CI/CD pipelines (GitHub Actions, GitLab CI, etc.)
2. **Never commit** `platformio.ini` with `custom_totp_secret` to version control
3. **Add `.env` to `.gitignore`** if using dotenv files
4. **Rotate secrets regularly** and regenerate `secret.h`

## Integration with CI/CD

### GitHub Actions Example

```yaml
jobs:
  build:
    runs-on: ubuntu-latest
    steps:
      - uses: actions/checkout@v3
      - uses: actions/setup-python@v4
      - run: pip install platformio
      - name: Build firmware
        env:
          TOTP_SECRET: ${{ secrets.TOTP_SECRET }}
        run: pio run -e firmware
```

### GitLab CI Example

```yaml
build:
  image: python:3.11
  variables:
    TOTP_SECRET: $TOTP_SECRET  # Set in GitLab CI/CD settings
  script:
    - pip install platformio
    - pio run -e firmware
```
