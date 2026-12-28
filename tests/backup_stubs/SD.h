#pragma once
#include "Arduino.h"
#define FILE_WRITE "w"
#define FILE_READ "r"
extern std::map<std::string, std::string> g_card;
extern size_t g_cardRoom;                   // bytes one file may take, to fill the card up
struct File {
    std::string *f = nullptr;
    explicit operator bool() const { return f; }
    size_t write(const uint8_t *b, size_t n) { n = n < g_cardRoom ? n : g_cardRoom; f->assign((const char *)b, n); return n; }
    size_t size() const { return f->size(); }
    void close() {}
};
struct SDClass {
    File open(const char *p, const char *mode) {
        File r;
        if (*mode == 'w') g_card[p] = "";
        if (g_card.count(p)) r.f = &g_card[p];
        return r;
    }
    bool exists(const char *p) { return g_card.count(p); }
    bool remove(const char *p) { return g_card.erase(p); }
    bool rename(const char *a, const char *b) {            // FAT refuses when the target is there
        if (!g_card.count(a) || g_card.count(b)) return false;
        g_card[b] = g_card[a]; g_card.erase(a); return true;
    }
};
extern SDClass SD;
