#pragma once
#include <stddef.h>
#include "weather.h"
// The Forecast app's other places: up to FORECAST_PLACES_MAX, each a zip code (or a city) and a
// name of the owner's own if they like, set at http://theorb.local/forecast. The knob goes
// through them; "here", the Orb's own location, always comes first and is where the app opens.
//
// The UI thread edits, turns and saves. The network task looks a new place up once (Open-Meteo's
// geocoder knows postcodes) and fetches a forecast only for the place on screen, kept for
// WEATHER_REFRESH_MS, so ten places cost no more requests than are looked at.
namespace fcplaces {
    constexpr int NAME_LEN = 33, QUERY_LEN = 41, FOUND_LEN = 48;
    enum State { EMPTY, LOOKING, FOUND, UNKNOWN };
    struct Place { char name[NAME_LEN]; char query[QUERY_LEN]; char found[FOUND_LEN]; State state; };

    void  begin();                                               // boot, UI thread: the saved places
    int   slots();                                               // how many the web page lists, 1..max
    void  setSlots(int n);
    void  get(int i, Place &out);
    void  set(int i, const char *name, const char *query);       // an empty query removes it

    void  enter();                                               // the app opened: here
    void  turn(int delta);
    bool  tick(bool onScreen, bool menuOpen);                    // UI loop; true = redraw the forecast
    // What the screen shows. False = here, and the rest is untouched. True = a place: w.valid
    // says whether its forecast is in, pos/count are for "2/5"; unknown = no such place.
    bool  current(WeatherSnapshot &w, char *name, size_t n, int &pos, int &count, bool &stale, bool &unknown);

    void  service(double homeLat, double homeLon, bool homeInUs); // network task, WiFi up

    // Which of the geocoder's answers a postcode means: the nearest to home. The same five
    // digits are a town in several countries.
    int   nearest(const double *lat, const double *lon, int n, double homeLat, double homeLon);
}
