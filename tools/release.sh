#!/usr/bin/env bash
# Release a new version of this fork: build, test, try it on the Orb, publish.
#
#     tools/release.sh 2.51.0                     # notes: the commit subjects since the last release
#     tools/release.sh 2.51.0 --notes notes.md    # your own notes
#     tools/release.sh 2.51.0 --dry-run           # everything except the Orb and publishing
#     tools/release.sh 2.51.0 --port /dev/ttyACM1
#
# Commit your changes first and plug the Orb in over USB. Nothing is published until the new
# version runs on your Orb and you type "yes". The GitHub release comes last, because it is what
# tells every Orb there is an update, and by then the install page has to have it.
#
# Stopped halfway? Fix the cause and run the same command again.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PATH:$HOME/.platformio/penv/bin" PYTHONDONTWRITEBYTECODE=1
ENV=esp32-s3-amoled-175; BUILD=.pio/build/$ENV; PY="$HOME/.platformio/penv/bin/python"

step() { printf '\n== %s\n' "$*"; }
die()  { printf '\nSTOPPED: %s\n' "$*" >&2; exit 1; }

VERSION=; NOTES=; DRY=; PORT=
while [ $# -gt 0 ]; do
  case $1 in
    --dry-run) DRY=1 ;;
    --notes)   NOTES=${2:?--notes needs a file}; shift ;;
    --port)    PORT=${2:?--port needs a device}; shift ;;
    [0-9]*|v[0-9]*) VERSION=${1#v} ;;
    *) sed -n '2,14s/^# \{0,1\}//p' "$0"; exit 1 ;;
  esac; shift
done
[[ $VERSION =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || die "say which version, like: tools/release.sh 2.51.0"
[ -z "$NOTES" ] || [ -s "$NOTES" ] || die "no notes in $NOTES"
define() { sed -n "s/^#define $1 *\"\([^\"]*\)\".*/\1/p" src/config.h; }
REPO=$(define ORB_UPDATE_REPO); PAGE=https://$(define ORB_UPDATE_PAGE); TAG=v$VERSION

step "Checking that $VERSION can be released from here"
for c in pio gh git g++ python3 curl; do command -v $c >/dev/null || die "$c is not installed"; done
[ "$(git branch --show-current)" = main ] || die "not on the main branch"
[ -z "$(git status --porcelain)" ] || die "there are uncommitted changes; commit them first (git status)"
git remote get-url origin | grep -qi "$REPO" || die "origin is not $REPO, where the Orbs look for updates"
gh auth status >/dev/null 2>&1 || die "not logged in to GitHub: gh auth login"
git fetch -q origin main gh-pages
git merge-base --is-ancestor origin/main main || die "GitHub's main has commits you do not: git pull --rebase"
LAST=$(gh api "repos/$REPO/releases/latest" --jq .tag_name) || die "could not read the latest release"
[ "$LAST" != "$TAG" ] || die "$TAG is already released; use a higher number"
[ "$(printf '%s\n' "${LAST#v}" "$VERSION" | sort -V | tail -1)" = "$VERSION" ] ||
  die "$VERSION is not higher than $LAST, so no Orb would take it for an update"
git rev-parse -q --verify "refs/tags/$LAST" >/dev/null || git fetch -q origin "refs/tags/$LAST:refs/tags/$LAST" ||
  die "could not fetch the tag $LAST"
if [ -z "$DRY" ]; then
  [ -n "$PORT" ] || PORT=$(ls /dev/ttyACM* 2>/dev/null | head -1) || true
  [ -n "$PORT" ] && [ -e "$PORT" ] || die "no Orb found over USB; plug it in"
fi
echo "releasing $VERSION (the last one was $LAST) to $REPO"

# Whatever happens: the secrets come back, the worktree goes, and a version that was never
# committed is taken out of config.h again.
TMP=$(mktemp -d); BUMPED=
finish() {
  [ ! -f "$TMP/secrets.h" ] || mv "$TMP/secrets.h" src/secrets.h
  [ -z "$BUMPED" ] || git checkout -q -- src/config.h
  [ ! -d "$TMP/pages" ] || git worktree remove --force "$TMP/pages" 2>/dev/null || true
  rm -rf "$TMP"
}
trap finish EXIT
trap 'exit 130' INT TERM

if [ "$(define FW_VERSION)" != "$VERSION" ]; then
  BUMPED=1
  sed -i "s/^\(#define FW_VERSION *\)\"[^\"]*\"/\1\"$VERSION\"/" src/config.h
  [ "$(define FW_VERSION)" = "$VERSION" ] || die "could not set FW_VERSION in src/config.h"
fi
[ ! -f src/secrets.h ] || mv src/secrets.h "$TMP/secrets.h"     # never in a public binary

step "Building and testing (about a minute)"
pio run -e $ENV >"$TMP/build.log" 2>&1 & B=$!
{
  set -e
  g++ -std=c++17 -include math.h -Itests/knob_stubs -Isrc tests/jig_test.cpp src/input_router.cpp -o "$TMP/t1"; "$TMP/t1"
  g++ -std=c++17 -Isrc tests/burnin_orbit_test.cpp -o "$TMP/t2"; "$TMP/t2"
  [ -d .pio/libdeps/native/ArduinoJson ] || pio pkg install -e native
  g++ -std=c++17 -Itests/backup_stubs -Isrc -I.pio/libdeps/native/ArduinoJson/src tests/settings_backup_test.cpp src/settings_backup.cpp -o "$TMP/t3"; "$TMP/t3"
  g++ -std=c++17 -Itests/places_stubs -Isrc tests/forecast_places_test.cpp src/forecast_places.cpp -o "$TMP/t4"; "$TMP/t4"
  python3 tests/backup_keys_check.py
} >"$TMP/tests.log" 2>&1 & T=$!
OK=1
wait $T || { OK=; echo "a test failed:"; tail -15 "$TMP/tests.log"; }
wait $B || { OK=; echo "the build failed:"; grep -E 'error|Error' "$TMP/build.log" | head -15; }
[ -n "$OK" ] || die "nothing was published"
grep -aqF "$VERSION" $BUILD/firmware.bin || die "the build does not carry $VERSION"

BOOT_APP0=$(find "$HOME/.platformio/packages" -name boot_app0.bin -path '*framework-arduinoespressif32*' | head -1)
ESPTOOL=$(ls "$HOME"/.platformio/packages/tool-esptoolpy*/esptool.py | head -1)
mkdir "$TMP/out"
"$PY" "$ESPTOOL" --chip esp32s3 merge_bin -o "$TMP/out/orb-os-$VERSION-full-dio.bin" \
  --flash_mode dio --flash_freq 80m --flash_size 16MB 0x0 $BUILD/bootloader.bin \
  0x8000 $BUILD/partitions.bin 0xe000 "$BOOT_APP0" 0x10000 $BUILD/firmware.bin >"$TMP/merge.log" 2>&1 ||
  { cat "$TMP/merge.log"; die "could not put the image together"; }
cp $BUILD/firmware.bin "$TMP/out/orb-os-$VERSION-app.bin"
python3 tools/make-orb-bundles.py "$TMP/themes" >/dev/null
git worktree add -q --detach "$TMP/pages" origin/gh-pages
python3 tools/publish-pages.py "$VERSION" "$TMP/out" "$TMP/pages" --no-push >/dev/null
if [ -n "$NOTES" ]; then cp "$NOTES" "$TMP/notes.md"; else
  { echo "**To update an Orb:** open $PAGE/ in Chrome or Edge on a computer, plug the Orb in with a USB-C data cable and click **Update my Orb**. WiFi, cameras, designs and settings are kept."
    echo; echo "New since ${LAST#v}:"; echo; git log --reverse --format='- %s' "$LAST..HEAD"; } >"$TMP/notes.md"
fi
echo "built, and every test passed"
step "The release notes"; cat "$TMP/notes.md"

if [ -n "$DRY" ]; then step "Dry run: this is where it would go on your Orb and then be published. Nothing was."; ls -l "$TMP/out"; exit 0; fi

step "Putting $VERSION on your Orb ($PORT)"
pio run -e $ENV -t upload --upload-port "$PORT" >"$TMP/flash.log" 2>&1 || { tail -5 "$TMP/flash.log"; die "could not write to the Orb; nothing was published"; }
cmp -s $BUILD/firmware.bin "$TMP/out/orb-os-$VERSION-app.bin" || die "the build changed on the way to the Orb; run this again"
"$PY" - "$PORT" "$VERSION" <<'PYEOF' || die "the Orb did not come up with $VERSION; nothing was published"
import json, re, serial, sys, time
s = serial.Serial(); s.port = sys.argv[1]; s.baudrate = 115200; s.timeout = 0.2; s.dtr = s.rts = False
time.sleep(3); s.open(); end = time.time() + 60; b = b''
while time.time() < end:
    s.write(b'?orb hello\n'); t = time.time() + 2
    while time.time() < t: b += s.read(4096)
    m = re.search(rb'!orb (\{.*"product".*\})', b)
    if m:
        fw = json.loads(m.group(1))['fw']; print('the Orb answers with', fw); sys.exit(fw != sys.argv[2])
sys.exit(1)
PYEOF

echo
read -rp "Look at your Orb and try what changed. Publish $VERSION for everyone? (yes/no) " A
[ "$A" = yes ] || die "nothing was published. Your Orb keeps the trial version until you flash another."

step "Publishing"
if [ -n "$BUMPED" ]; then git commit -qm "$VERSION: release" -- src/config.h; BUMPED=; fi
git push -q origin main; echo "code pushed"
git -C "$TMP/pages" add -A
git -C "$TMP/pages" diff --cached --quiet || git -C "$TMP/pages" commit -qm "Install page: The Orb OS $VERSION"
git -C "$TMP/pages" push -q origin HEAD:gh-pages; echo "install page pushed; waiting for it to go live"
LIVE=
for _ in $(seq 60); do
  if curl -fsS -m 10 "$PAGE/firmware.json?$RANDOM" 2>/dev/null | cmp -s - "$TMP/pages/firmware.json"; then LIVE=1; break; fi
  sleep 5
done
[ -n "$LIVE" ] || die "the install page is not showing $VERSION yet. Orbs were not told. Run the same command again in a few minutes."
gh release create "$TAG" -R "$REPO" --target "$(git rev-parse HEAD)" --title "The Orb OS $VERSION" \
  --notes-file "$TMP/notes.md" "$TMP"/out/*.bin "$TMP"/themes/*.orb
step "Done. $VERSION is out; Orbs notice within a day."
echo "The link to send: $PAGE/"
