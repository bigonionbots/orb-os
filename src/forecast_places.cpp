// See forecast_places.h.
#include "forecast_places.h"
#include "config.h"
#include <ctype.h>
#include <math.h>
#include <mutex>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef ARDUINO
#include <Arduino.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <esp_heap_caps.h>
#include "diag_log.h"
#include "net_fetch.h"
#include "weather_client.h"
#else
#include <lvgl.h>
#define millis lv_tick_get
#endif

namespace fcplaces {
namespace {
struct Entry {
    Place p;
    double lat, lon;
    WeatherSnapshot w;
    uint32_t gotAt;      // millis() of w
    uint32_t retryAt;    // not before this, after a failure; 0 = at once
    bool unsaved;        // looked up, not yet written down
};
std::mutex s_m;          // guards everything below; never held across a request
Entry *s_e = nullptr;
int  s_slots = 1;
int  s_sel = -1;         // -1 = here
bool s_onScreen = false;
bool s_dirty = false;    // something the screen shows has changed
int      s_turn = 0;     // UI thread only
uint32_t s_turnAt = 0;

constexpr uint32_t STALE_MS = 2UL * 60 * 60 * 1000;   // as forecast_view's own

bool usable(int i) { return s_e && i >= 0 && i < FORECAST_PLACES_MAX && s_e[i].p.state != EMPTY; }
int  countLocked() { int n = 0; for (int i = 0; i < FORECAST_PLACES_MAX; ++i) n += usable(i); return n; }
int  step(int from, int dir) {       // here (-1), then each place in use, and round again
    for (int i = from + dir;; i += dir) {
        if (i < -1) i = FORECAST_PLACES_MAX - 1;
        if (i >= FORECAST_PLACES_MAX) i = -1;
        if (i == -1 || usable(i)) return i;
    }
}
}   // namespace

int nearest(const double *lat, const double *lon, int n, double homeLat, double homeLon) {
    int best = -1; double bestD = 1e18;
    for (int i = 0; i < n; ++i) {
        double dLon = fabs(lon[i] - homeLon); if (dLon > 180) dLon = 360 - dLon;
        const double x = dLon * cos((lat[i] + homeLat) * M_PI / 360.0), y = lat[i] - homeLat, d = x * x + y * y;
        if (d < bestD) { bestD = d; best = i; }
    }
    return best;
}

void begin() {
#ifdef ARDUINO
    s_e = (Entry *)heap_caps_calloc(FORECAST_PLACES_MAX, sizeof(Entry), MALLOC_CAP_SPIRAM);
    if (!s_e) { diag::log("forecast places PSRAM alloc failed"); return; }
    Preferences p;
    p.begin("capsuleradar", true);
    s_slots = p.getInt("fcCnt", 1);
    for (int i = 0; i < FORECAST_PLACES_MAX; ++i) {
        char k[8], b[96] = "";
        Entry &e = s_e[i];
        snprintf(k, sizeof(k), "fcQ%d", i);
        if (!p.isKey(k)) continue;
        p.getString(k, e.p.query, sizeof(e.p.query));
        if (!e.p.query[0]) continue;
        snprintf(k, sizeof(k), "fcN%d", i);
        if (p.isKey(k)) p.getString(k, e.p.name, sizeof(e.p.name));
        e.p.state = LOOKING;
        snprintf(k, sizeof(k), "fcP%d", i);                       // "lat|lon|name", from the last lookup
        if (p.isKey(k)) p.getString(k, b, sizeof(b));
        char *a = strchr(b, '|'), *c = a ? strchr(a + 1, '|') : nullptr;
        if (c) {
            e.lat = atof(b); e.lon = atof(a + 1);
            snprintf(e.p.found, sizeof(e.p.found), "%s", c + 1);
            e.p.state = FOUND;
        }
    }
    p.end();
#else
    s_e = (Entry *)calloc(FORECAST_PLACES_MAX, sizeof(Entry));
#endif
}

int slots() {
    std::lock_guard<std::mutex> l(s_m);
    int n = s_slots;
    for (int i = 0; i < FORECAST_PLACES_MAX; ++i) if (usable(i) && n < i + 1) n = i + 1;
    return n < 1 ? 1 : n > FORECAST_PLACES_MAX ? FORECAST_PLACES_MAX : n;
}

void setSlots(int n) {
    n = n < 1 ? 1 : n > FORECAST_PLACES_MAX ? FORECAST_PLACES_MAX : n;
    { std::lock_guard<std::mutex> l(s_m); if (n == s_slots) return; s_slots = n; }
#ifdef ARDUINO
    Preferences p; p.begin("capsuleradar", false); p.putInt("fcCnt", n); p.end();
#endif
}

void get(int i, Place &out) {
    std::lock_guard<std::mutex> l(s_m);
    if (usable(i)) out = s_e[i].p; else out = Place{};
}

void set(int i, const char *name, const char *query) {
    if (!s_e || i < 0 || i >= FORECAST_PLACES_MAX) return;
    bool newName, newQuery;
    Place now;
    {
        std::lock_guard<std::mutex> l(s_m);
        Entry &e = s_e[i];
        Place want = {};
        snprintf(want.query, sizeof(want.query), "%s", query ? query : "");
        if (want.query[0]) snprintf(want.name, sizeof(want.name), "%s", name ? name : "");   // no place, no name
        newName  = strcmp(want.name, e.p.name) != 0;
        newQuery = strcmp(want.query, e.p.query) != 0;
        // Saving again is also how to ask again about one that was not found.
        if (!newName && !newQuery && e.p.state != UNKNOWN) return;
        if (newQuery || e.p.state == UNKNOWN) {
            e = Entry{};
            e.p = want;
            e.p.state = want.query[0] ? LOOKING : EMPTY;
        } else {
            memcpy(e.p.name, want.name, sizeof(e.p.name));
        }
        if (!usable(s_sel)) s_sel = -1;
        s_dirty = true;
        now = e.p;
    }
#ifdef ARDUINO
    char k[8];
    Preferences p;
    p.begin("capsuleradar", false);
    if (newName)  { snprintf(k, sizeof(k), "fcN%d", i); p.putString(k, now.name); }
    if (newQuery) {
        snprintf(k, sizeof(k), "fcP%d", i); if (p.isKey(k)) p.remove(k);
        snprintf(k, sizeof(k), "fcQ%d", i); p.putString(k, now.query);
    }
    p.end();
#endif
}

void enter() {
    std::lock_guard<std::mutex> l(s_m);
    s_sel = -1; s_turn = 0;
}

void turn(int delta) { s_turn += delta; s_turnAt = millis(); }

bool tick(bool onScreen, bool menuOpen) {
    // Once the knob is still, as the Livestream does: the first half of a rock is an ordinary
    // turn, and passing four places must not ask for the weather of each.
    if (menuOpen || !onScreen) s_turn = 0;
    int   saveAt = -1;
    char  line[96];
    bool  redraw;
    {
        std::lock_guard<std::mutex> l(s_m);
        s_onScreen = onScreen;
        if (s_turn && s_e && millis() - s_turnAt >= FORECAST_TURN_MS) {
            const int dir = s_turn > 0 ? 1 : -1, was = s_sel;
            for (int k = (s_turn * dir) % (countLocked() + 1); k > 0; --k) s_sel = step(s_sel, dir);
            s_turn = 0;
            if (s_sel != was) s_dirty = true;
        }
        for (int i = 0; s_e && i < FORECAST_PLACES_MAX && saveAt < 0; ++i) {
            if (!s_e[i].unsaved) continue;
            s_e[i].unsaved = false;
            saveAt = i;
            snprintf(line, sizeof(line), "%.5f|%.5f|%s", s_e[i].lat, s_e[i].lon, s_e[i].p.found);
        }
        redraw = s_dirty && onScreen;
        s_dirty = false;            // off screen nothing is lost: opening the app draws afresh
    }
#ifdef ARDUINO
    if (saveAt >= 0) {
        char k[8];
        snprintf(k, sizeof(k), "fcP%d", saveAt);
        Preferences p; p.begin("capsuleradar", false); p.putString(k, line); p.end();
    }
#endif
    return redraw;
}

bool current(WeatherSnapshot &w, char *name, size_t n, int &pos, int &count, bool &stale, bool &unknown) {
    std::lock_guard<std::mutex> l(s_m);
    count = countLocked() + 1;
    pos = 1;
    stale = unknown = false;
    if (!usable(s_sel)) return false;
    for (int i = 0; i <= s_sel; ++i) pos += usable(i);
    const Entry &e = s_e[s_sel];
    w = e.w;
    unknown = e.p.state == UNKNOWN;
    stale = e.w.valid && millis() - e.gotAt > STALE_MS;
    if (e.p.name[0]) {
        snprintf(name, n, "%s", e.p.name);
    } else {
        snprintf(name, n, "%s", e.p.found[0] ? e.p.found : e.p.query);
        if (char *comma = strchr(name, ',')) *comma = 0;    // the town only, as on every screen
    }
    return true;
}

#ifdef ARDUINO
namespace {
enum Answer { NO_ANSWER, NOTHING, GOT };
Answer lookup(const char *query, double homeLat, double homeLon, bool homeInUs, double &lat, double &lon, char *found, size_t fn) {
    bool digits = true;
    for (const char *c = query; *c; ++c) if (!isdigit((unsigned char)*c)) digits = false;
    char url[320];
    int n = snprintf(url, sizeof(url), "http://geocoding-api.open-meteo.com/v1/search?name=");
    for (const char *c = query; *c && n < (int)sizeof(url) - 80; ++c) {
        if (isalnum((unsigned char)*c)) url[n++] = *c;
        else n += snprintf(url + n, sizeof(url) - n, "%%%02X", (unsigned char)*c);
    }
    // Five digits typed in the United States are a US zip code, also where a Mexican town with
    // the same ones is nearer.
    snprintf(url + n, sizeof(url) - n, "&count=10&language=en&format=json%s",
             digits && strlen(query) == 5 && homeInUs ? "&countryCode=US" : "");
    uint8_t *body = nullptr; size_t len = 0;
    if (!net_fetch_psram(url, ADSB_USER_AGENT, &body, &len, 65536, 4000, 8000)) return NO_ANSWER;
    JsonDocument filter, doc;
    for (const char *f : { "name", "admin1", "country_code", "latitude", "longitude" }) filter["results"][0][f] = true;
    const bool bad = (bool)deserializeJson(doc, (const char *)body, len, DeserializationOption::Filter(filter));
    heap_caps_free(body);
    if (bad) return NO_ANSWER;
    double la[10], lo[10];
    int k = 0;
    JsonArrayConst res = doc["results"].as<JsonArrayConst>();
    for (JsonObjectConst r : res) { if (k == 10) break; la[k] = r["latitude"] | 0.0; lo[k] = r["longitude"] | 0.0; ++k; }
    if (!k) return NOTHING;
    const int at = digits ? nearest(la, lo, k, homeLat, homeLon) : 0;   // a city: the geocoder's own order, by size
    lat = la[at]; lon = lo[at];
    const char *sub = res[at]["admin1"] | (res[at]["country_code"] | "");
    snprintf(found, fn, "%s%s%s", res[at]["name"] | "", sub[0] ? ", " : "", sub);
    return GOT;
}
}   // namespace

void service(double homeLat, double homeLon, bool homeInUs) {
    int look = -1, fetch = -1;
    char q[QUERY_LEN];
    double lat = 0, lon = 0;
    const uint32_t now = millis();
    {
        std::lock_guard<std::mutex> l(s_m);
        if (!s_e) return;
        auto due = [&](const Entry &e) { return !e.retryAt || (int32_t)(now - e.retryAt) >= 0; };
        for (int i = 0; i < FORECAST_PLACES_MAX && look < 0; ++i)
            if (s_e[i].p.state == LOOKING && due(s_e[i])) look = i;
        if (s_onScreen && usable(s_sel)) {
            const Entry &e = s_e[s_sel];
            if (e.p.state == LOOKING && due(e)) look = s_sel;       // the one being looked at first
            if (e.p.state == FOUND && due(e) && (!e.w.valid || now - e.gotAt > WEATHER_REFRESH_MS)) { fetch = s_sel; look = -1; }
        }
        const int i = fetch >= 0 ? fetch : look;
        if (i < 0) return;
        memcpy(q, s_e[i].p.query, sizeof(q));
        lat = s_e[i].lat; lon = s_e[i].lon;
    }
    if (look >= 0) {
        char found[FOUND_LEN] = "";
        const Answer a = lookup(q, homeLat, homeLon, homeInUs, lat, lon, found, sizeof(found));
        std::lock_guard<std::mutex> l(s_m);
        Entry &e = s_e[look];
        if (strcmp(q, e.p.query) != 0) return;                      // edited meanwhile
        e.retryAt = 0;
        if (a == NO_ANSWER) { e.retryAt = millis() + 30000UL; if (!e.retryAt) e.retryAt = 1; }
        else if (a == NOTHING) e.p.state = UNKNOWN;
        else { e.lat = lat; e.lon = lon; memcpy(e.p.found, found, sizeof(found)); e.p.state = FOUND; e.unsaved = true; }
        s_dirty = true;
        Serial.printf("[places] %d looked up: %s\n", look + 1, a == GOT ? "found" : a == NOTHING ? "unknown" : "no answer");
        return;
    }
    WeatherSnapshot w;
    const bool ok = weather_fetch(lat, lon, w);
    std::lock_guard<std::mutex> l(s_m);
    Entry &e = s_e[fetch];
    if (strcmp(q, e.p.query) != 0) return;
    e.retryAt = 0;
    if (ok) { e.w = w; e.gotAt = millis(); s_dirty = true; }
    else    { e.retryAt = millis() + 15000UL; if (!e.retryAt) e.retryAt = 1; }
    Serial.printf("[places] forecast for place %d: %s in %lu ms\n", fetch + 1, ok ? "ok" : "failed", (unsigned long)(millis() - now));
}
#else
void service(double, double, bool) {}
#endif
}   // namespace fcplaces
