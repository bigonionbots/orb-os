#pragma once
// The owner's settings as a file on the SD card, and back (Settings > Backup, /backup).
//
// The settings live in NVS, which a flash erase or Settings > Reset wipes and which stays
// behind when the card moves to another Orb. This copies them to /orb-settings.json.
//
// WHAT IS COPIED IS A LIST (KEYS in the .cpp), never "everything but": a key nobody listed
// stays out. That is how the WiFi passwords and the theme token stay off the card, now and
// after the next setting is added. Camera addresses ARE in it, with any login they contain.
//
// UI thread only: it reads and writes the card.
#include <stddef.h>

namespace settings_backup {

enum Result { DONE, NO_CARD, NO_MEMORY, WRITE_FAILED, NO_FILE, BAD_FILE, STORE_FULL };

// Writes the file. The one it replaces is kept as /orb-settings-old.json: pressing Save where
// Restore was meant, on an Orb that was just reset, must not cost the only good copy.
Result save(const char *when);          // `when` is shown again by info(); "" if the clock is not set

// Checks the whole file first and changes nothing unless all of it can be used. Then the
// settings are in NVS and the caller restarts the Orb, which is what loads them.
Result restore();

// When the backup on the card was saved, for the screen. NO_FILE when there is none.
Result info(char *when, size_t n);

const char *text(Result r);             // in the Orb's language

} // namespace settings_backup
