#ifndef DS3231_H
#define DS3231_H

#include <Arduino.h>

#include "DateTime.h"

/*
 * DS3231 RTC driver (I2C, 0x68).
 *
 * A namespace, not a class: there is exactly one RTC on the bus, and its only
 * state — the oscillator-stop snapshot — is process-wide. The flag lives as a
 * file-static in ds3231.cpp rather than in an object, so a second `DS3231`
 * object cannot silently hold a divergent copy of it.
 */
namespace DS3231
{
    /* Start the I2C bus and snapshot the chip's status register.
     *
     * Deliberately READ-ONLY: it never writes a register, so it cannot mark a
     * time as valid that was never written. Returns false if the chip does not
     * ACK on the bus (i.e. it is absent or miswired). */
    bool begin();

    bool setTime(const RtcDateTime &dateTime);

    /* Fills the caller's struct. Returns false on I2C failure or if the chip's
     * fields are out of range. */
    bool getTime(RtcDateTime &dateTime);

    /* Unix seconds, or 0 when the RTC is unusable: missing, unreadable,
     * holding out-of-range fields, or reporting a stopped oscillator. Callers
     * can treat 0 as "no time" without second-guessing it. */
    uint32_t getUnixTime();

    /* -------------------------- Seeder-only call -------------------------
     * The firmware must never call this: only the time-setter program is in a
     * position to declare a time real. */

    /* Commit a freshly written time: clear OSF (the time is now valid) and
     * EOSC (keep running from the backup cell when VCC is removed).
     *
     * Call ONLY after setTime() has returned true. Clearing OSF any earlier —
     * or after a write that failed — tells the next boot that stale register
     * contents are a real clock, and the firmware would then type codes
     * derived from a bogus date instead of reporting ERR_RTC. */
    bool commitTime();
}

#endif // DS3231_H