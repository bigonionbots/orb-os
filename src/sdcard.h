#pragma once
#include <stdint.h>

// microSD (TF) slot. Verified SPI-mode pins from the official Waveshare
// ESP32-S3-Touch-AMOLED-1.75 schematic (SD-CARD block): GPIO1=MOSI, GPIO2=SCK,
// GPIO3=MISO, GPIO41=CS. Do NOT guess these — see docs/HARDWARE.md.
namespace sdcard {
    bool begin();          // mounts at /sd; false if no card is present
    bool mounted();
    uint64_t sizeBytes();

    // Is there internal RAM enough to open a file? newlib takes a lock for every stream from
    // internal RAM only and restarts the chip when it cannot have one, so a caller that opens
    // many files on somebody's press (the theme list) asks first and does without instead.
    bool canOpen();
}
