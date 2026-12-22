#pragma once
#include <lvgl.h>
// "Livestream" app for the shell: one network camera at a time, full screen. The source is an
// MJPEG stream or a snapshot URL, set in Settings > Livestream or at
// http://theorb.local/livestream. main.cpp keeps up to LIVECAM_MAX of them in NVS and decides
// which one is on; this view knows only the current one. The connection exists only while this app is the current one,
// so it costs nothing anywhere else (see livecam_view.cpp).
namespace livecamview {
    void      init();                  // build the screen, start the (sleeping) stream task
    lv_obj_t* screen();                // the app's LVGL screen (hand to app_shell::add)
    void      onEnter();               // open the stream and take the canvas
    void      onExit();                // close the stream, give the canvas and frame buffers back
    // Show this camera from now on; url "" means none. `label` is shown over the picture for a
    // moment, "" for no label. Call from the UI thread. Takes effect at once if the stream is
    // open. Does not save anything: main.cpp's livestream functions do.
    void      setStream(const char *url, const char *label);
}
