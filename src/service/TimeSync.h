#ifndef TIME_SYNC_H
#define TIME_SYNC_H

#include <Arduino.h>

namespace timesync {
    void begin(const char* primaryHost);
    bool synced();
    uint64_t nowMs();
}

#endif