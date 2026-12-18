#pragma once
#include <cstddef>

struct Location {
    float lat        = 0;
    float lon        = 0;
    char  city[32]   = {};
    char  region[32] = {};
    char  tz[48]     = {};
    int   utcOffset  = 0;   // seconds, from ip-api "offset" field
    bool  valid      = false;
};

extern Location g_location;

bool locationFetch();   // hits ip-api.com, caches in NVS
void locationLoad();    // loads NVS cache into g_location
void locationApplyAlias();              // display-only name override
void locationSetAlias(const char *a);   // "" clears, persists in NVS
// Manual location: geocode a 5-digit US ZIP (Open-Meteo, keyless) and store it
// in the same loc_* NVS keys the automatic lookup uses. A reboot afterwards
// re-runs time sync and every data fetch against the new coordinates.
bool locationSetZip(const char *zip);
// Back to the automatic /geo lookup.
bool locationSetAuto();
// Geocode a US ZIP without touching the stored location (used by the capture
// build's serial self-test).
bool locationZipLookup(const char *zip, float *lat, float *lon,
                       char *city, size_t cityLen, char *region, size_t regionLen,
                       char *tz, size_t tzLen, int *utcOffset);
