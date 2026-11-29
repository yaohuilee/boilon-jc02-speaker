#pragma once

#include "radio_catalog.h"

enum { RADIO_HLS_BYTES = 8192, RADIO_HLS_SEGMENTS = 32 };

typedef struct {
    const char *uris[RADIO_HLS_SEGMENTS];
    unsigned long first;
    unsigned count;
} RadioHlsPlaylist;

bool radio_hls_parse(char *text, RadioHlsPlaylist *playlist);
bool radio_hls_url(const char *base, const char *reference, char out[RADIO_URL_BYTES]);
