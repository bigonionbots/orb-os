// The Forecast app's places: the order of the knob, removing one, and which town a postcode means.
#include "forecast_places.h"
#include "config.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>
static unsigned g_ms = 1000;
extern "C" unsigned lv_tick_get(void) { return g_ms; }
static int at() { WeatherSnapshot w; char n[40]; int p, c; bool s, u; fcplaces::current(w, n, sizeof n, p, c, s, u); return p; }
static void go(int d) { fcplaces::turn(d); g_ms += FORECAST_TURN_MS; fcplaces::tick(true, false); }
int main() {
    using namespace fcplaces;
    begin();
    go(1); assert(at() == 1);                                    // nowhere else to go
    set(0, "", "27401"); set(2, "Up north", "05846"); set(9, "", "10001");
    assert(slots() == 10);
    go(1); assert(at() == 2); go(1); assert(at() == 3); go(1); assert(at() == 4); go(1); assert(at() == 1);
    go(-1); assert(at() == 4); go(-2); assert(at() == 2); go(5); assert(at() == 3);   // several detents at once, and round
    WeatherSnapshot w; char n[40]; int p, c; bool s, u;
    assert(current(w, n, sizeof n, p, c, s, u) && !u && !strcmp(n, "Up north") && c == 4 && !w.valid);
    turn(1); tick(true, false); assert(at() == 3);               // the knob has not settled
    tick(true, true); g_ms += 1000; tick(true, false); assert(at() == 3);   // it was a rock: the menu opened
    set(2, "Up north", ""); assert(at() == 1);                   // the one on screen was removed
    Place pl; get(2, pl); assert(pl.state == EMPTY && !pl.name[0]);
    go(1); enter(); assert(at() == 1);                           // the app always opens here
    set(11, "", "x"); set(-1, "", "x");                          // out of range: ignored
    const double la[] = { 49.2, 36.07 }, lo[] = { 1.17, -79.79 };
    assert(nearest(la, lo, 2, 30.4, -91.2) == 1 && nearest(la, lo, 2, 51.3, 7.6) == 0);
    const double la2[] = { 0, 0 }, lo2[] = { -179, 100 };
    assert(nearest(la2, lo2, 2, 0, 179) == 0);                   // across the date line
    puts("forecast places: all good");
}
