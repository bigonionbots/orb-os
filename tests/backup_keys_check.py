#!/usr/bin/env python3
"""Every setting the firmware saves is in the backup's list, with the type it is saved as.

A setting added later and forgotten in src/settings_backup.cpp would silently not be in the
owner's backup, and one listed with the wrong type would come back as its default. This reads
the source, so neither can happen unnoticed. Left out on purpose goes in LEFT_OUT, with why.
"""
import pathlib
import re
import sys

LEFT_OUT = {
    "needsWifiSetup": "state of the setup, not a setting",
    "wifiPhone": "one restart into the phone setup, not a setting",
    "wifiBakSsid": "WiFi", "wifiBakPass": "WiFi password",
    "themeMigV2": "one-time migration",
    "wxZoom2": "no longer read",
    "tleAt": "satellite data, downloaded again",
    "pcSeen": "last episode seen", "pcNew": "episode waiting", "pcShow": "episode waiting",
    "pcTitle": "episode waiting", "pcWhen": "episode waiting", "pcDur": "episode waiting",
    "pcArt": "cover on the card",
}
OTHER_NAMESPACES = {"token", "owner", "fwseen", "t", "__v", "__n"}   # orbpull, orb, meshbudget, routes
# Keys that reach put...() through a variable, and where: checked by hand.
VARIABLE = {"main.cpp": {"k", "ks", "kp", "APP_SW[i].key"}, "radio.cpp": {"k"}, "forecast_places.cpp": {"k"}, "chime_library.cpp": {"NVS_KEY"},
            "sat_view.cpp": {"key"}, "route_client.cpp": {"key"}, "settings_backup.cpp": {"k"}}
TYPES = {"Bool": "BOOL", "Int": "INT", "UInt": "UINT", "UShort": "USHORT", "UChar": "UCHAR",
         "Float": "FLOAT", "Double": "DOUBLE", "String": "STR"}

src = pathlib.Path(__file__).resolve().parent.parent / "src"
backup = (src / "settings_backup.cpp").read_text()
table = backup[backup.index("const Key KEYS[]"):backup.index("struct Series")]
listed = dict(re.findall(r'\{"(\w+)",\s*(\w+)\}', table))
bad = []
for f in sorted(src.glob("*.cpp")):
    text = f.read_text(errors="replace")
    for kind, arg in re.findall(r'\bpw?2?\w*\.put(\w+)\(\s*("[^"]+"|[^,]+),', text):
        if kind not in TYPES:
            continue
        if not arg.startswith('"'):
            if arg not in VARIABLE.get(f.name, set()):
                bad.append(f"{f.name}: saves under {arg}, a variable this check does not know")
            continue
        key = arg.strip('"')
        if key in LEFT_OUT or key in OTHER_NAMESPACES:
            if key in listed:
                bad.append(f"{key}: both listed and left out")
        elif key not in listed:
            bad.append(f"{f.name}: {key} is saved but not in the backup")
        elif listed[key] != TYPES[kind]:
            bad.append(f"{f.name}: {key} is saved as {TYPES[kind]}, the backup says {listed[key]}")
main = (src / "main.cpp").read_text()
switches = re.findall(r'\{ app_shell::APP_\w+,\s*"(\w+)"', main[main.index("APP_SW[] = {"):main.index("APP_SW_N =")])
bad += [f"app switch {k} is not in the backup" for k in switches if listed.get(k) != "BOOL"]
if not switches or len(listed) < 40:
    bad.append("this check no longer finds the tables it reads")
print("\n".join(bad) if bad else f"backup keys: {len(listed)} settings and {len(switches)} app switches, all good")
sys.exit(bool(bad))
