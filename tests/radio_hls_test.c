#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "radio_hls.h"

int main(int argc, char **argv)
{
    char media[] = "#EXTM3U\r\n#EXT-X-MEDIA-SEQUENCE:37\r\n#EXTINF:10,\r\n../a/chunk.ts?q=https://x\r\n"
                   "#EXTINF:10,\r\n/remote/segment.ts\r\n";
    RadioHlsPlaylist playlist;
    assert(radio_hls_parse(media, &playlist));
    assert(playlist.first == 37 && playlist.count == 2);
    const char *base = "https://example.test/hls/radio/index.m3u8?token=1";
    char url[RADIO_URL_BYTES];
    assert(radio_hls_url(base, playlist.uris[0], url));
    assert(!strcmp(url, "https://example.test/hls/a/chunk.ts?q=https://x"));
    assert(radio_hls_url(base, playlist.uris[1], url));
    assert(!strcmp(url, "https://example.test/remote/segment.ts"));
    assert(radio_hls_url(base, "//other.test/segment.ts", url));
    assert(!strcmp(url, "https://other.test/segment.ts"));
    assert(radio_hls_url(base, "http://other.test/segment.ts", url));
    assert(!strcmp(url, "http://other.test/segment.ts"));
    assert(radio_hls_url(base, "./clip/../next.ts", url));
    assert(!strcmp(url, "https://example.test/hls/radio/next.ts"));
    assert(radio_hls_url("http://example.test", "next.ts", url));
    assert(!strcmp(url, "http://example.test/next.ts"));
    assert(!radio_hls_url(base, "file:///dev/null", url));
    assert(!radio_url_valid("http://user@example.test/live.m3u8"));
    assert(!radio_url_valid("https:///no-host"));
    assert(!radio_url_valid("https://example.test/live #local"));

    char master[] = "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=200000\na/index.m3u8\n";
    char vod[] = "#EXTM3U\n#EXTINF:10,\nclip.ts\n#EXT-X-ENDLIST\n";
    char encrypted[] = "#EXTM3U\n#EXT-X-KEY:METHOD=AES-128,URI=\"key\"\n#EXTINF:10,\na.ts\n";
    char fragmented[] = "#EXTM3U\n#EXT-X-MAP:URI=\"init.mp4\"\n#EXTINF:10,\na.m4s\n";
    assert(!radio_hls_parse(master, &playlist));
    assert(!radio_hls_parse(vod, &playlist));
    assert(!radio_hls_parse(encrypted, &playlist));
    assert(!radio_hls_parse(fragmented, &playlist));

    for (unsigned i = 0; i < radio_defaults.count; ++i) {
        assert(radio_station_valid(&radio_defaults.stations[i]));
    }
    for (int i = 1; i < argc; ++i) {
        char text[RADIO_HLS_BYTES];
        FILE *file = fopen(argv[i], "rb");
        assert(file);
        const size_t length = fread(text, 1, sizeof(text) - 1, file);
        assert(feof(file) && fclose(file) == 0);
        text[length] = 0;
        assert(radio_hls_parse(text, &playlist));
        assert(playlist.count && playlist.first > 0);
    }
    puts("JC-02 live HLS parser passed.");
    return 0;
}
