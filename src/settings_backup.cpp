#include "settings_backup.h"
#include "config.h"
#include "lang.h"
#include "radio.h"
#include "sdcard.h"
#include "theme_sd.h"
#include <Arduino.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <SD.h>
#include "esp_heap_caps.h"

namespace {

constexpr const char *FILE_NOW = "/orb-settings.json";
constexpr const char *FILE_OLD = "/orb-settings-old.json";
constexpr const char *FILE_NEW = "/orb-settings.tmp";
constexpr int    FORMAT   = 1;
constexpr size_t FILE_MAX = 64 * 1024;
constexpr size_t STR_MAX  = 1100;            // the longest is "recents", eight cities as JSON

// The type a key has in NVS. It has to match the put/get its owner uses: NVS keeps the type
// with the value, and reading it as another one finds nothing.
enum Type : uint8_t { BOOL, INT, UINT, USHORT, UCHAR, FLOAT, DOUBLE, STR };
struct Key { const char *key; Type type; };

// A new setting the owner makes belongs in this list. Not in it, on purpose: the WiFi networks
// and passwords, what an app remembers for itself (satellite data, the last podcast episode,
// the MeshCore budget) and the one-time migration flags.
const Key KEYS[] = {
    // where the Orb is, and its clock
    {"homeLat", DOUBLE}, {"homeLon", DOUBLE}, {"locSet", BOOL}, {"homeName", STR}, {"recents", STR},
    {"tz", STR}, {"tzSrc", UCHAR},
    // display
    {"lang", INT}, {"themeSlug", STR}, {"appTheme", INT}, {"bright", INT}, {"idledim", UINT},
    {"orbit", BOOL}, {"autopage", USHORT}, {"bigtext", BOOL}, {"rotDeg", INT}, {"rot", INT},
    {"nightMode", INT}, {"nightFrom", UCHAR}, {"nightTo", UCHAR},
    // sound and alarm
    {"vol", INT}, {"mute", BOOL}, {"sndRadar", BOOL}, {"sndSpecial", BOOL}, {"sndChime", BOOL},
    {"chimeIdx", INT}, {"chimeSel", STR}, {"alOn", BOOL}, {"alMin", USHORT},
    // units, weather, flight tracker
    {"units", INT}, {"wxUnits", INT}, {"rangeKm", FLOAT}, {"theme", INT}, {"sweep", BOOL},
    {"airports", BOOL}, {"hideground", BOOL}, {"minalt", INT}, {"milonly", BOOL}, {"acclass", BOOL},
    {"traillen", INT}, {"maxac", INT}, {"alertmode", INT}, {"proxkm", FLOAT},
    // which apps are on: APP_SW in main.cpp
    {"apClock", BOOL}, {"apFlight", BOOL}, {"apRain", BOOL}, {"apFcast", BOOL}, {"apGlobe", BOOL},
    {"satShow", BOOL}, {"meshShow", BOOL}, {"lsShow", BOOL}, {"radShow", BOOL}, {"strShow", BOOL},
    {"prShow", BOOL},
    // what the apps show
    {"meshId", STR}, {"pcFeed", STR}, {"pcOn", BOOL},
    {"spPlz", STR}, {"spCC", STR}, {"spLat", FLOAT}, {"spLon", FLOAT},
    {"rdCnt", INT}, {"rdSel", INT}, {"rdVol", INT}, {"lsCnt", INT}, {"lsSel", INT}, {"lsFit", BOOL}, {"fcCnt", INT},
};
// The numbered ones: station i is rdN<i> and rdU<i>, camera i is lsName<i> and lsUrl<i>, and
// the first camera has no number (ls_key() in main.cpp). Forecast place i is fcN<i>, fcQ<i> and
// where it was found, fcP<i>.
struct Series { const char *pre; int count; bool firstBare; };
const Series SERIES[] = {
    {"rdN", radio::MAX_STATIONS, false}, {"rdU", radio::MAX_STATIONS, false},
    {"lsName", LIVECAM_MAX, true}, {"lsUrl", LIVECAM_MAX, true},
    {"fcN", FORECAST_PLACES_MAX, false}, {"fcQ", FORECAST_PLACES_MAX, false}, {"fcP", FORECAST_PLACES_MAX, false},
};

// Every key of both lists, in order. fn returns false to stop; so does this.
template <typename F> bool each_key(F fn) {
    for (const Key &k : KEYS) if (!fn(k.key, k.type)) return false;
    for (const Series &s : SERIES)
        for (int i = 0; i < s.count; ++i) {
            char k[16];
            if (i == 0 && s.firstBare) snprintf(k, sizeof(k), "%s", s.pre);
            else                       snprintf(k, sizeof(k), "%s%d", s.pre, i);
            if (!fn(k, STR)) return false;
        }
    return true;
}

// Twenty addresses are several KB of JSON: PSRAM, like the other documents of this size.
struct PsramAlloc : ArduinoJson::Allocator {
    void *allocate(size_t n) override { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM); }
    void  deallocate(void *p) override { heap_caps_free(p); }
    void *reallocate(void *p, size_t n) override { return heap_caps_realloc(p, n, MALLOC_CAP_SPIRAM); }
} s_psram;

struct Held { Held() { theme_sd::lock(); } ~Held() { theme_sd::unlock(); } };

// A setting never saved is written as null. That is what tells "was at its default" (restore
// removes the key) from "this firmware is newer than the backup" (restore leaves it alone).
bool collect(JsonObject out) {
    char *buf = (char *)heap_caps_malloc(STR_MAX, MALLOC_CAP_SPIRAM);
    if (!buf) return false;
    Preferences p;
    const bool open = p.begin("capsuleradar", true);
    if (open) each_key([&](const char *k, Type t) {
        char key[16];                       // char[]: ArduinoJson copies it, k may be a local
        snprintf(key, sizeof(key), "%s", k);
        if (!p.isKey(k)) { out[key] = nullptr; return true; }
        switch (t) {
            case BOOL:   out[key] = p.getBool(k);   break;
            case INT:    out[key] = p.getInt(k);    break;
            case UINT:   out[key] = p.getUInt(k);   break;
            case USHORT: out[key] = p.getUShort(k); break;
            case UCHAR:  out[key] = p.getUChar(k);  break;
            case FLOAT:  out[key] = p.getFloat(k);  break;
            case DOUBLE: out[key] = p.getDouble(k); break;
            case STR:    buf[0] = 0; p.getString(k, buf, STR_MAX); out[key] = buf; break;
        }
        return true;
    });
    p.end();
    heap_caps_free(buf);
    return open;
}

bool fits(JsonVariantConst v, Type t) {
    switch (t) {
        case BOOL:   return v.is<bool>();
        case INT:    return v.is<int>();
        case UINT:   return v.is<unsigned>();
        case USHORT: return v.is<uint16_t>();
        case UCHAR:  return v.is<uint8_t>();
        case FLOAT:  return v.is<float>();
        case DOUBLE: return v.is<double>();
        case STR:    return v.is<const char *>() && strlen(v.as<const char *>()) < STR_MAX;
    }
    return false;
}

bool store(Preferences &p, const char *k, Type t, JsonVariantConst v) {
    switch (t) {
        case BOOL:   return p.putBool(k, v.as<bool>());
        case INT:    return p.putInt(k, v.as<int>());
        case UINT:   return p.putUInt(k, v.as<unsigned>());
        case USHORT: return p.putUShort(k, v.as<uint16_t>());
        case UCHAR:  return p.putUChar(k, v.as<uint8_t>());
        case FLOAT:  return p.putFloat(k, v.as<float>());
        case DOUBLE: return p.putDouble(k, v.as<double>());
        case STR: {  // putString returns the length, so 0 is also what a stored "" returns
            const char *s = v.as<const char *>();
            return p.putString(k, s) == strlen(s) && p.isKey(k);
        }
    }
    return false;
}

settings_backup::Result read_file(JsonDocument &doc) {
    using namespace settings_backup;
    if (!sdcard::mounted()) return NO_CARD;
    if (!sdcard::canOpen()) return NO_MEMORY;
    // Power lost between the two renames in save() leaves only the new file, complete.
    const char *path = theme_sd::exists(FILE_NOW) ? FILE_NOW : theme_sd::exists(FILE_NEW) ? FILE_NEW : nullptr;
    if (!path) return NO_FILE;
    size_t len = 0;
    uint8_t *raw = theme_sd::read_whole(path, len, FILE_MAX);
    if (!raw) return BAD_FILE;
    const DeserializationError e = deserializeJson(doc, (const char *)raw, len);
    theme_sd::free(raw);
    if (e == DeserializationError::NoMemory) return NO_MEMORY;
    if (e || doc["orbSettings"] != FORMAT || !doc["settings"].is<JsonObjectConst>()) return BAD_FILE;
    return DONE;
}

} // namespace

settings_backup::Result settings_backup::save(const char *when) {
    if (!sdcard::mounted()) return NO_CARD;
    if (!sdcard::canOpen()) return NO_MEMORY;
    JsonDocument doc(&s_psram);
    doc["orbSettings"] = FORMAT;
    doc["firmware"] = FW_VERSION;
    doc["saved"] = String(when ? when : "");
    if (!collect(doc["settings"].to<JsonObject>()) || doc.overflowed()) return NO_MEMORY;

    const size_t len = measureJsonPretty(doc);
    char *out = (char *)heap_caps_malloc(len + 1, MALLOC_CAP_SPIRAM);
    if (!out) return NO_MEMORY;
    serializeJsonPretty(doc, out, len + 1);

    // Written beside the old one and put in its place only when all of it is on the card.
    Held held;
    bool ok = false;
    if (File f = SD.open(FILE_NEW, FILE_WRITE)) {
        ok = f.write((const uint8_t *)out, len) == len;
        f.close();
    }
    heap_caps_free(out);
    if (ok) {
        File f = SD.open(FILE_NEW, FILE_READ);
        ok = f && f.size() == len;
        if (f) f.close();
    }
    if (!ok) { SD.remove(FILE_NEW); return WRITE_FAILED; }
    if (SD.exists(FILE_NOW)) {
        if (SD.exists(FILE_OLD)) SD.remove(FILE_OLD);
        if (!SD.rename(FILE_NOW, FILE_OLD)) return WRITE_FAILED;
    }
    return SD.rename(FILE_NEW, FILE_NOW) ? DONE : WRITE_FAILED;
}

settings_backup::Result settings_backup::restore() {
    JsonDocument doc(&s_psram);
    const Result r = read_file(doc);
    if (r != DONE) return r;
    const JsonObjectConst in = doc["settings"];

    if (!each_key([&](const char *k, Type t) {
            const JsonVariantConst v = in[k];
            return v.isNull() || fits(v, t);
        })) return BAD_FILE;
    if (!in["homeLat"].isNull() && fabs(in["homeLat"].as<double>()) > 90)  return BAD_FILE;
    if (!in["homeLon"].isNull() && fabs(in["homeLon"].as<double>()) > 180) return BAD_FILE;

    Preferences p;
    if (!p.begin("capsuleradar", false)) return STORE_FULL;
    // Removed first, which makes the room the new ones may need.
    each_key([&](const char *k, Type) {
        if (in[k].isNull() && in[k].is<JsonVariantConst>() && p.isKey(k)) p.remove(k);
        return true;
    });
    bool all = true;
    each_key([&](const char *k, Type t) {
        const JsonVariantConst v = in[k];
        if (!v.isNull() && !store(p, k, t, v)) all = false;
        return true;
    });
    p.end();
    return all ? DONE : STORE_FULL;
}

settings_backup::Result settings_backup::info(char *when, size_t n) {
    if (n) when[0] = 0;
    JsonDocument doc(&s_psram);
    const Result r = read_file(doc);
    if (r == DONE) snprintf(when, n, "%s", doc["saved"] | "");
    return r;
}

const char *settings_backup::text(Result r) {
    switch (r) {
        case DONE:           return "OK";
        case NO_CARD:      return tr("No SD card", "Keine SD-Karte");
        case NO_MEMORY:    return tr("Memory is short, try again", "Speicher knapp, nochmal versuchen");
        case WRITE_FAILED: return tr("Could not write to the card", "Karte nicht beschreibbar");
        case NO_FILE:      return tr("No backup on the card", "Keine Sicherung auf der Karte");
        case BAD_FILE:     return tr("The backup cannot be read", "Sicherung nicht lesbar");
        case STORE_FULL:   return tr("Not every setting fitted", "Nicht alles hat gepasst");
    }
    return "";
}
