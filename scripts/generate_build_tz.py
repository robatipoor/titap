#!/usr/bin/env python3
"""
PlatformIO pre-build hook: inject the build machine's UTC offset into the
seeder (src/set_rtc/main.cpp).

The seeder stamps the DS3231 with UTC derived from __DATE__/__TIME__, which are
the *compiler's local time*. Converting them to UTC needs the offset of the
machine doing the build; detecting it here removes a hand-edited #define that
was easy to forget and easy to get wrong.

Two things this gets right that a naive version does not:

1. DST. What applies is the offset IN EFFECT NOW, not standard time.
   time.timezone is standard time, so a New York build in July would be given
   -300 (EST) instead of -240 (EDT) — the RTC would be an hour out and every
   code the token generates would be silently rejected. Python reads the same
   system timezone the compiler does, so datetime.now().astimezone() agrees
   with __TIME__ by construction. Half-hour zones (Tehran +03:30, India +05:30,
   Newfoundland -03:30) are handled too.

2. Staleness. __DATE__/__TIME__ are macro expansions, so SCons — which decides
   what to rebuild from file CONTENT — cannot see that they depend on the
   clock. Left alone it reuses an object file whose baked-in time is minutes or
   days old, seeding the RTC with the time of the previous *compile*. The
   BUILD_STAMP define changes on every build, which changes the compile command
   line and so forces the recompile that refreshes __DATE__/__TIME__.

Only [env:seed-rtc] needs any of this — the firmware env never reads a clock.

Note: SConscripts are exec'd without `__file__`, hence Import("env") at the
bottom rather than anything path-relative.
"""

import sys
import time
from datetime import datetime


def local_utc_offset_minutes():
    """Return the offset in effect right now, in minutes east of UTC.

    DST-aware: this is the offset that actually applies at this instant, which
    is what __DATE__/__TIME__ were rendered against. Returns None when the host
    has no usable timezone database, so the caller can leave the source's own
    fallback in place rather than inject a wrong value.
    """
    offset = datetime.now().astimezone().utcoffset()
    return None if offset is None else int(offset.total_seconds() // 60)


def format_offset(minutes):
    """Render minutes as +HH:MM / -HH:MM, for the log line.

    divmod on the magnitude, not //60 on a signed value: floor division would
    render -270 as -05:30 instead of -04:30.
    """
    sign = "-" if minutes < 0 else "+"
    hours, mins = divmod(abs(minutes), 60)
    return f"{sign}{hours:02d}:{mins:02d}"


def inject(env):
    """Pre-build hook body (extra_scripts = pre:scripts/generate_build_tz.py)."""
    if env.subst("$PIOENV") != "seed-rtc":
        return  # only the seeder converts a build timestamp

    # Unconditional, and deliberately not read by the firmware: it exists so the
    # compile command line differs on every build, which is what makes SCons
    # recompile the seeder and refresh __DATE__/__TIME__ (see the module note).
    defines = [("BUILD_STAMP", int(time.time()))]

    minutes = local_utc_offset_minutes()
    if minutes is None:
        sys.stderr.write(
            "[generate_build_tz] WARNING: could not read the local UTC offset, "
            "so BUILD_MACHINE_UTC_OFFSET_MINUTES keeps its fallback value — set "
            "it by hand in src/set_rtc/main.cpp. The RTC would otherwise be "
            "seeded with a time that is off by your UTC offset.\n")
    else:
        defines.append(("BUILD_MACHINE_UTC_OFFSET_MINUTES", minutes))
        sys.stderr.write(
            f"[generate_build_tz] build machine UTC offset "
            f"{format_offset(minutes)} ({minutes} min) from the system "
            f"timezone\n")

    # env.Append, not AddBuildMiddleware: the middleware form does not put the
    # values on the compile command line at all, which fails silently — the
    # seeder would quietly fall back to the hardcoded offset in main.cpp and
    # seed the RTC wrong for every timezone but that one.
    #
    # The cost is that changing an env-wide define invalidates every object in
    # this env, so the seeder fully rebuilds (~0.5 s) on each build. That is the
    # price of the freshness guarantee below, and it is paid only by the
    # one-shot seeder env, never by the firmware.
    env.Append(CPPDEFINES=defines)


# PlatformIO runs this file through SCons (extra_scripts = pre:...), which execs
# it with Import() injected and no __file__ — hence the $PIOENV/$PROJECT_DIR
# style above. It is never imported as a module, so running it by hand raises
# NameError: this only ever runs as part of a build.
Import("env")  # noqa: F821 — injected by SCons; binds the module-global env
inject(env)  # noqa: F821
