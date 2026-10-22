#ifndef DS3231_H
#define DS3231_H

#include <Arduino.h>

#include "date_time.h"

/*
 * DS3231 RTC driver (I2C, 0x68).
 *
 * Free functions, not a namespace: there is exactly one RTC on the bus, and
 * its only state — whether the bus has been initialized — is process-wide. The flag
 * lives as a file-static in ds3231.cpp rather than in an object, so a second
 * copy of it cannot silently diverge.
 */

/* Start the I2C bus and check that the chip's status register is readable.
 *
 * Deliberately READ-ONLY: it never writes a register, so it cannot mark a
 * time as valid that was never written. Returns false if the chip does not
 * ACK on the bus (i.e. it is absent or miswired). */
bool ds3231_begin(void);

bool ds3231_set_time(const rtc_date_time_t *date_time);

/* Fills the caller's struct. Returns false on I2C failure or if the chip's
 * fields are malformed or outside the supported 2000–2099 calendar. */
bool ds3231_get_time(rtc_date_time_t *date_time);

/* Unix seconds, or 0 when the RTC is unusable: missing, unreadable,
 * holding out-of-range fields, or reporting a stopped oscillator. Callers
 * can treat 0 as "no time" without second-guessing it. */
uint32_t ds3231_get_unix_time(void);

/* -------------------------- Seeder-only call -------------------------
 * The firmware must never call this: only the time-setter program is in a
 * position to declare a time real. */

/* Commit a freshly written time: clear OSF (the time is now valid) and
 * EOSC (keep running from the backup cell when VCC is removed).
 *
 * Call ONLY after ds3231_set_time() has returned true. Clearing OSF any
 * earlier — or after a write that failed — tells the next boot that stale
 * register contents are a real clock, and the firmware would then type
 * codes derived from a bogus date instead of reporting ERR_RTC. */
bool ds3231_commit_time(void);

#endif /* DS3231_H */
