# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

Firmware for **The Orb**: a round 466×466 AMOLED desk instrument on the Waveshare
ESP32-S3-Touch-AMOLED-1.75, driven by a rotary knob. Clock, flight tracker, weather,
satellites, radio and more, all dressed by themes on the SD card.

This is TechTobi's fork (`Techtobi83/orb-os`) of Zion Brock's Orb firmware
(`Ziplock78/orb-firmware`), branched at 2.16.36. That in turn came from Quique Tortosa's
Capsule Radar. Many comments and scripts were written for Zion's setup; see
[Upstream leftovers](#upstream-leftovers) before trusting a path or a workflow.

## Commands

`pio` lives at `~/.platformio/penv/bin/pio` if it is not on the PATH.

```bash
pio run -e esp32-s3-amoled-175                  # build the firmware
pio run -e esp32-s3-amoled-175 -t upload        # build + flash over USB-C
pio run -e esp32-s3-amoled-175-ota -t upload    # flash over WiFi (theorb.local)
pio device monitor -b 115200                    # serial log; also takes ?orb commands

pio run -e native -t exec                       # desktop simulator (needs SDL2 dev files + libcurl)
scripts/sim_dev.sh                              # simulator that rebuilds on every change
```

There is no linter, and a few host tests: the knob's rock gesture, the pixel shift, the settings backup, the forecast's places. What there is:

```bash
g++ -std=c++17 -include math.h -Itests/knob_stubs -Isrc tests/jig_test.cpp src/input_router.cpp -o /tmp/jig_test && /tmp/jig_test
                                                   # add -DJIG_SIM_TEST -pthread to test sim_knob.cpp instead
g++ -std=c++17 -Isrc tests/burnin_orbit_test.cpp -o /tmp/orbit_test && /tmp/orbit_test
g++ -std=c++17 -Itests/backup_stubs -Isrc -I.pio/libdeps/native/ArduinoJson/src tests/settings_backup_test.cpp src/settings_backup.cpp -o /tmp/backup_test && /tmp/backup_test
g++ -std=c++17 -Itests/places_stubs -Isrc tests/forecast_places_test.cpp src/forecast_places.cpp -o /tmp/places_test && /tmp/places_test
python3 tests/backup_keys_check.py                 # every saved setting is in the backup's list, or left out on purpose
SIM_SELFTEST=1 .pio/build/native/program           # drives knob -> menu -> settings through the real input router
.pio/build/native/program --themeshot <prefix>     # headless captures of what the device renders
```

Other capture modes (`--settingsshot`, `--wxshot`, `--wifishot`, `--knobshot`, ...) are
listed with their reasons at the top of `main()` in `src/sim_main.cpp`. The simulator reads
themes from `sim/sdcard/themes/` (gitignored, so copy them in from `themes/`).

The simulator runs the same UI source, so layout and interaction are real. It says nothing
about frame time, PSRAM, SD latency, WiFi or panel colour: those need an Orb.

`native` has its own explicit `build_src_filter` in `platformio.ini`. A new portable `.cpp`
must be added there or the simulator will not link; the device build picks up everything.

## Architecture

**Two cores.** The Arduino `loop()` on core 1 is the UI thread: LVGL 8, every screen's
drawing, the web server and the USB command handler. `adsb_task` on core 0 does the
networking: WiFi, aircraft, weather and the rest. The aircraft list is shared under
`g_ac_mutex`. Some apps add workers on core 0 (audio, livecam, satellites, MP3 decoding).

- Never block the UI thread: no network and no `delay()`.
- Read the SD card from the UI thread. The one exception is chime streaming on the audio
  task, under `theme_sd::lock()`; that lock does not cover every other reader.
- Only the UI thread touches LVGL objects.
- Free a buffer from the task that writes it.

**Memory decides most designs.** Read `docs/memory.md` before allocating anything large.
Internal RAM (~320 KB) is the scarce pool, not PSRAM. Ask for `MALLOC_CAP_SPIRAM`
explicitly. Screens take memory in `onEnter` and release it in `onExit`.

**Input takes one path.** `input_router` alone decides what a turn, push, swipe or tap means,
for both device and simulator. It drives `app_shell`, which holds the list of apps and the
menu. Do not handle the knob anywhere else.

**Apps** are LVGL screens registered with `app_shell::add()`. `app_shell::Slot` must match
the registration order in both `main.cpp` and `sim_main.cpp`; `verifySlots()` checks it at
boot because it has drifted twice. `*_ENABLED` switches in `config.h` decide which apps a
build carries. News, Ticker and Surveillance are compiled out on purpose, not dead code.

**Themes** own the look: backgrounds, glass, fonts, colours and layout. Each is a folder of
`*_style.json`, PNGs and fonts, parsed into the model in `theme_style.*`. When something
looks wrong, first ask whether the firmware drew it wrong or the theme asked for it.

- Art is baked into the `themeart` flash partition and drawn memory-mapped (`theme_art*`);
  the SD/PNG path is the fallback.
- Filename suffixes: `_n` is the night version, `_de` the German one.
- `THEME_CAPS` in `theme_style.h` is the capability level. A shipped theme parameter is
  never removed.
- The public themes are in `themes/`, drawn by the `tools/theme_*` scripts.

**Settings** live in NVS under the namespace `capsuleradar`. Never rename it: every existing
Orb would look factory reset. They are edited on the Orb (`settings_view`) and on the web
interface at `http://theorb.local` (served from `main.cpp`).

**USB protocol**: `orb_link.*` answers `?orb ...` lines on the serial port with tagged JSON.
The install page uses it, and it is handy for debugging (`?orb hello`, `?orb mem`).

**Text** on screen is English and German: use `tr("English", "Deutsch")` from `lang.h`.

## Adding or changing a screen

Read `docs/adding-a-screen.md` first. It is the checklist of standard parts (background,
glass, per-slot typefaces, text controls, margins, version keys, capability level).

## Releasing

Commit the work, plug an Orb in, and run `tools/release.sh X.Y.Z` (`--dry-run` stops before the
Orb and before anything is published). It bumps `FW_VERSION`, moves `src/secrets.h` aside, builds
and runs the host tests, flashes the Orb, asks, then pushes `main`, updates the install page on
`gh-pages` (`tools/publish-pages.py`) and creates the GitHub release with the binaries and `.orb`
themes. The release is last on purpose: Orbs compare their version with the latest one daily.

A changed binary under an old version is invisible to them. The install page needs the DIO image;
a QIO bootloader header boot-loops some boards.

`.github/workflows/release.yml` runs by hand only in this fork; its release notes are Zion's.

Commit subjects for a versioned change read `2.47.0: what it does for the owner`. User-facing
changes update README.md too.

## Working rules

1. **Firmware runs on a real Orb before it is published**, however clean the build is.
2. **One item, one commit.** Two items in one pile cannot be undone separately.
3. **Personal permissions go in `.claude/settings.local.json`**, never `settings.json`, which
   is not gitignored.
4. **A regression found in your own recent commit outranks the task in hand.** Say so early.
5. **When something must never happen, make the shared path enforce it.** A comment beside
   one call site protects one call site. A comment cannot fail; a guard can.

## Guardrails

- Tunables and pins live in `src/config.h`. The pins are verified; never guess a new one.
- Be gentle with the free APIs and keep the User-Agent honest. The intervals and daily caps in
  `config.h` are deliberate; MeshCore's hard request limit follows a real block.
- The aircraft feed is polled only while the tracker is on screen, apart from the slow
  special-alert check, because constant TLS fragments internal RAM.
- Nothing about the owner's camera, network or private themes belongs in git.

## Upstream leftovers

These belong to Zion's workflow and do not work for this fork as they stand:

- `tools/publish-firmware.sh`, `ship.sh`, `release-firmware.sh`, `orb-deploy.sh` and
  `audit.py` expect an Orb Studio checkout, Zion's paths or his repository.
- `CUT-nn`, `UX-nnn` and `TC-nnn` in comments cite Zion's planning documents, which are not
  in this repository.
- `RELEASE_NOTES.md` stops at 2.16.36. This fork's notes are on its GitHub releases.
- `docs/ARCHITECTURE.md` is right about memory and baked art but behind on touch and the app
  list. README.md is the current description of features.
