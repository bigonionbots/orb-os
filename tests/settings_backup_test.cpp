// The settings backup (src/settings_backup.cpp) against a pretend NVS and SD card.
//   g++ -std=c++17 -Itests/backup_stubs -Isrc -I.pio/libdeps/native/ArduinoJson/src
//       tests/settings_backup_test.cpp src/settings_backup.cpp -o /tmp/backup_test && /tmp/backup_test
#include "settings_backup.h"
#include "sdcard.h"
#include "theme_sd.h"
#include "lang.h"
#include <Preferences.h>
#include <SD.h>

std::map<std::string, NvsValue> g_nvs;
std::map<std::string, std::string> g_card;
size_t g_cardRoom = 1 << 20;
int g_nvsRoom = -1;
SDClass SD;
static bool s_mounted = true;
bool sdcard::mounted() { return s_mounted; }
bool sdcard::canOpen() { return true; }
bool lang::de() { return false; }
static int s_locked = 0;
void theme_sd::lock()   { ++s_locked; }
void theme_sd::unlock() { --s_locked; }
bool theme_sd::exists(const char *p) { return g_card.count(p); }
void theme_sd::free(uint8_t *b) { ::free(b); }
uint8_t *theme_sd::read_whole(const char *p, size_t &len, size_t most) {
    if (!g_card.count(p) || g_card[p].empty() || g_card[p].size() > most) return nullptr;
    len = g_card[p].size();
    uint8_t *b = (uint8_t *)malloc(len);
    memcpy(b, g_card[p].data(), len);
    return b;
}

static int s_fail = 0;
#define CHECK(c) do { if (!(c)) { ++s_fail; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
using namespace settings_backup;

static bool same(const std::map<std::string, NvsValue> &a, const std::map<std::string, NvsValue> &b) {
    if (a.size() != b.size()) { printf("  %zu keys, expected %zu\n", b.size(), a.size()); return false; }
    for (auto &k : a) {
        auto i = b.find(k.first);
        if (i == b.end() || i->second.type != k.second.type || i->second.s != k.second.s || fabs(i->second.n - k.second.n) > 1e-7) {
            printf("  %s differs\n", k.first.c_str()); return false;
        }
    }
    return true;
}

int main() {
    Preferences p;
    p.putDouble("homeLat", 52.5200083); p.putDouble("homeLon", -13.4049542); p.putBool("locSet", true);
    p.putFloat("rangeKm", 37.5f); p.putUInt("idledim", 4294967295u); p.putUShort("alMin", 1425);
    p.putUChar("nightFrom", 22); p.putInt("rotDeg", -90); p.putString("homeName", "Köln \"Süd\"\\");
    p.putBool("strShow", false); p.putBool("prShow", false);
    char k[8], u[201];
    memset(u, 'x', 200); u[200] = 0; memcpy(u, "http://", 7);
    for (int i = 0; i < 10; ++i) {
        snprintf(k, sizeof(k), "rdU%d", i); p.putString(k, u);
        if (i) snprintf(k, sizeof(k), "lsUrl%d", i); else strcpy(k, "lsUrl");
        p.putString(k, "http://cam/?a=1&b=2");
    }
    p.putString("rdU3", "");                                // cleared is a value too
    const auto owner = g_nvs;
    // Not the owner's to carry on a card.
    p.putString("wifiBakSsid", "HomeNet"); p.putString("wifiBakPass", "TopSecret");
    p.putBool("needsWifiSetup", false);

    char when[24];
    CHECK(info(when, sizeof(when)) == NO_FILE);
    CHECK(restore() == NO_FILE);
    CHECK(save("2026-12-28 14:20") == DONE);
    CHECK(info(when, sizeof(when)) == DONE && !strcmp(when, "2026-12-28 14:20"));
    const std::string first = g_card["/orb-settings.json"];
    CHECK(first.find("TopSecret") == std::string::npos && first.find("HomeNet") == std::string::npos);
    printf("largest realistic file: %zu bytes\n", first.size());

    // A wiped Orb gets all of it back, and nothing else.
    g_nvs.clear();
    CHECK(restore() == DONE);
    CHECK(same(owner, g_nvs));

    // An Orb set up differently ends up the same, and keeps its WiFi.
    g_nvs = owner;
    p.putInt("bright", 10); p.putString("rdN5", "extra"); p.putDouble("homeLat", 1); p.putString("wifiBakPass", "TopSecret");
    CHECK(restore() == DONE);
    CHECK(p.isKey("wifiBakPass"));
    g_nvs.erase("wifiBakPass");
    CHECK(same(owner, g_nvs));                              // bright and rdN5 are at their defaults again

    // A setting the backup's firmware did not know stays as it is.
    g_nvs = owner; p.putInt("bright", 10);
    std::string older = first;
    const size_t at = older.find("\"bright\"");
    older.erase(at, older.find('\n', at) - at);
    g_card["/orb-settings.json"] = older;
    CHECK(restore() == DONE && p.getInt("bright") == 10);

    // A second save keeps the first one.
    g_card["/orb-settings.json"] = first;
    CHECK(save("") == DONE && g_card["/orb-settings-old.json"] == first && !g_card.count("/orb-settings.tmp"));
    CHECK(save("x") == DONE && g_card.size() == 2);
    // A full card leaves the backup there was.
    const std::string last = g_card["/orb-settings.json"];
    g_cardRoom = 100;
    CHECK(save("y") == WRITE_FAILED && g_card["/orb-settings.json"] == last && !g_card.count("/orb-settings.tmp"));
    g_cardRoom = 1 << 20;
    // Power lost between the two renames: the new file is used.
    g_card["/orb-settings.tmp"] = last; g_card.erase("/orb-settings.json");
    CHECK(info(when, sizeof(when)) == DONE && !strcmp(when, "x"));
    CHECK(save("z") == DONE && info(when, sizeof(when)) == DONE && !strcmp(when, "z"));

    // Anything wrong anywhere in the file, and nothing is changed.
    auto bad = [&](const char *from, const char *to) {
        std::string f = first; const size_t i = f.find(from);
        if (i == std::string::npos) { printf("  no %s in the file\n", from); return false; }
        f.replace(i, strlen(from), to); g_card["/orb-settings.json"] = f;
        g_nvs.clear(); p.putInt("bright", 10);
        return restore() == BAD_FILE && g_nvs.size() == 1;
    };
    CHECK(bad("\"locSet\": true", "\"locSet\": \"yes\""));
    CHECK(bad("\"alMin\": 1425", "\"alMin\": 70000"));
    CHECK(bad("52.52", "152.52"));
    CHECK(bad("\"orbSettings\": 1", "\"orbSettings\": 2"));
    CHECK(bad("\"settings\": {", "\"settings\": ["));
    g_card["/orb-settings.json"] = first.substr(0, first.size() / 2);
    CHECK(restore() == BAD_FILE);

    // Out of room in the store is reported, not swallowed.
    g_card["/orb-settings.json"] = first; g_nvs.clear(); g_nvsRoom = 5;
    CHECK(restore() == STORE_FULL);
    g_nvsRoom = -1;

    s_mounted = false;
    CHECK(save("") == NO_CARD && restore() == NO_CARD);
    CHECK(s_locked == 0);
    printf(s_fail ? "%d FAILED\n" : "settings backup: all good\n", s_fail);
    return s_fail != 0;
}
