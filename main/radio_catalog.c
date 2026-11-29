#include "radio_catalog.h"

#include <string.h>

const RadioCatalog radio_defaults = {
    .count = 3,
    .stations = {
        [STATION_ECONOMY] = {1, "经济之声", "http://ngcdn002.cnr.cn/live/jjzs/index.m3u8"},
        [STATION_CHINA] = {2, "中国之声", "http://ngcdn001.cnr.cn/live/zgzs/index.m3u8"},
        [STATION_MUSIC] = {3, "音乐之声", "http://ngcdn002.cnr.cn/live/yyzs/index.m3u8"},
    },
};

bool radio_url_valid(const char *url)
{
    if (strlen(url) >= RADIO_URL_BYTES) return false;
    const char *host;
    if (!strncmp(url, "http://", 7)) host = url + 7;
    else if (!strncmp(url, "https://", 8)) host = url + 8;
    else return false;
    const size_t authority = strcspn(host, "/?");
    if (!authority || strcspn(host, "@") < authority) return false;
    for (const unsigned char *p = (const unsigned char *)host; *p; ++p) {
        if (*p <= 32 || *p >= 127 || strchr("#\"<>\\", *p)) return false;
    }
    return true;
}

bool radio_station_valid(const RadioStation *station)
{
    if (!memchr(station->name, 0, sizeof(station->name)) ||
        !memchr(station->url, 0, sizeof(station->url)) || !radio_url_valid(station->url)) return false;
    const unsigned char *p = (const unsigned char *)station->name;
    bool visible = false;
    while (*p) {
        unsigned byte = *p++;
        if (byte < 32 || byte == 127) return false;
        if (byte < 128) {
            visible |= byte != ' ';
            continue;
        }
        // BMP UTF-8. Reject invalid, overlong and surrogate sequences.
        if (byte >= 0xc2 && byte <= 0xdf) {
            if ((*p++ & 0xc0) != 0x80) return false;
            visible = true;
            continue;
        }
        if (byte < 0xe0 || byte > 0xef || !p[0] || !p[1] ||
            (p[0] & 0xc0) != 0x80 || (p[1] & 0xc0) != 0x80 ||
            (byte == 0xe0 && p[0] < 0xa0) || (byte == 0xed && p[0] >= 0xa0)) return false;
        visible = true;
        p += 2;
    }
    return visible;
}
