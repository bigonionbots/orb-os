#pragma once
#include "Arduino.h"
// As NVS does: the type is stored with the value, and a read as another type finds nothing.
struct NvsValue { char type; std::string s; double n; };
extern std::map<std::string, NvsValue> g_nvs;
extern int g_nvsRoom;                       // new keys that still fit; <0 = no limit
struct Preferences {
    bool begin(const char *ns, bool) { return !strcmp(ns, "capsuleradar"); }
    void end() {}
    bool isKey(const char *k) { return g_nvs.count(k); }
    bool remove(const char *k) { return g_nvs.erase(k); }
    size_t put(const char *k, char t, double n, const std::string &s, size_t len) {
        if (strlen(k) > 15) return 0;
        if (!g_nvs.count(k) && g_nvsRoom == 0) return 0;
        if (!g_nvs.count(k) && g_nvsRoom > 0) --g_nvsRoom;
        g_nvs[k] = {t, s, n};
        return len;
    }
    double get(const char *k, char t) { auto i = g_nvs.find(k); return i != g_nvs.end() && i->second.type == t ? i->second.n : 0; }
#define NUM(N, T, C, L) size_t put##N(const char *k, T v) { return put(k, C, v, "", L); } T get##N(const char *k) { return (T)get(k, C); }
    NUM(Bool, bool, 'c', 1) NUM(UChar, uint8_t, 'c', 1) NUM(Int, int, 'i', 4) NUM(UInt, unsigned, 'u', 4)
    NUM(UShort, uint16_t, 'h', 2) NUM(Float, float, 'f', 4) NUM(Double, double, 'd', 8)
#undef NUM
    size_t putString(const char *k, const char *v) { return put(k, 's', 0, v, strlen(v)); }
    size_t getString(const char *k, char *out, size_t cap) {
        auto i = g_nvs.find(k);
        if (i == g_nvs.end() || i->second.type != 's' || i->second.s.size() >= cap) return 0;
        strcpy(out, i->second.s.c_str());
        return i->second.s.size() + 1;
    }
};
