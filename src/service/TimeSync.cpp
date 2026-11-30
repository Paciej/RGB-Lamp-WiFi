#include "TimeSync.h"
#include <esp_sntp.h>
#include <sys/time.h>

static volatile bool g_synced = false;
static bool g_started = false;
static char g_host[66];

static void onSync(struct timeval*) { g_synced = true; }

void timesync::begin(const char* host) {
    if (g_started) return;
    g_started = true;
    strlcpy(g_host, host, sizeof(g_host));
    sntp_set_time_sync_notification_cb(onSync);
    sntp_set_sync_mode(SNTP_SYNC_MODE_SMOOTH);
    sntp_set_sync_interval(15UL * 60UL * 1000UL);
    configTime(0, 0, g_host, "pool.ntp.org");
}

bool timesync::synced() { return g_synced; }

uint64_t timesync::nowMs() {
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    return (uint64_t)tv.tv_sec * 1000ULL + tv.tv_usec * 0.001;
}