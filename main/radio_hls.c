#include "radio_hls.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

bool radio_hls_parse(char *text, RadioHlsPlaylist *playlist)
{
    *playlist = (RadioHlsPlaylist){0};
    char *rest;
    char *line = strtok_r(text, "\r\n", &rest);
    if (!line || strcmp(line, "#EXTM3U")) return false;
    bool segment = false, sequence = false;
    for (line = strtok_r(NULL, "\r\n", &rest); line; line = strtok_r(NULL, "\r\n", &rest)) {
        if (!strncmp(line, "#EXT-X-MEDIA-SEQUENCE:", 22)) {
            if (sequence || playlist->count || line[22] < '0' || line[22] > '9') return false;
            errno = 0;
            char *end;
            playlist->first = strtoul(line + 22, &end, 10);
            if (*end || errno == ERANGE) return false;
            sequence = true;
        } else if (!strncmp(line, "#EXTINF:", 8)) {
            if (segment) return false;
            segment = true;
        } else if (!strncmp(line, "#EXT-X-STREAM-INF:", 18) ||
                   !strncmp(line, "#EXT-X-MAP:", 11) ||
                   !strncmp(line, "#EXT-X-BYTERANGE:", 17) ||
                   (!strncmp(line, "#EXT-X-KEY:", 11) && strcmp(line + 11, "METHOD=NONE")) ||
                   !strcmp(line, "#EXT-X-ENDLIST")) {
            return false;
        } else if (*line != '#') {
            if (!segment || playlist->count == RADIO_HLS_SEGMENTS) return false;
            playlist->uris[playlist->count++] = line;
            segment = false;
        }
    }
    return !segment && playlist->count && playlist->first <= ULONG_MAX - playlist->count;
}

bool radio_hls_url(const char *base, const char *reference, char out[RADIO_URL_BYTES])
{
    if (!*reference) return false;
    const char *scheme = strstr(base, "://");
    if (!scheme) return false;
    const char *authority = scheme + 3;
    const char *path = authority + strcspn(authority, "/?");
    const char *end = base + strcspn(base, "?");
    int length;
    const char *delimiter = strpbrk(reference, ":/?");
    if (delimiter && *delimiter == ':') {
        length = snprintf(out, RADIO_URL_BYTES, "%s", reference);
    } else if (reference[0] == '/' && reference[1] == '/') {
        length = snprintf(out, RADIO_URL_BYTES, "%.*s:%s", (int)(scheme - base), base, reference);
    } else if (reference[0] == '/') {
        length = snprintf(out, RADIO_URL_BYTES, "%.*s%s", (int)(path - base), base, reference);
    } else if (reference[0] == '?') {
        length = snprintf(out, RADIO_URL_BYTES, "%.*s%s", (int)(end - base), base, reference);
    } else {
        const char *directory = end;
        while (directory > path && directory[-1] != '/') --directory;
        length = snprintf(out, RADIO_URL_BYTES, "%.*s%s%s", (int)(directory - base), base,
                          directory == path ? "/" : "", reference);
    }
    if (length < 0 || length >= RADIO_URL_BYTES || !radio_url_valid(out)) return false;

    // Remove dot segments in the path, leaving the query untouched.
    const char *resolved_host = strstr(out, "://") + 3;
    char *resolved_path = out + (resolved_host - out) + strcspn(resolved_host, "/?");
    if (*resolved_path != '/') return true;
    const char *input = resolved_path;
    char *write = resolved_path;
    while (*input == '/') {
        const char *part = ++input;
        const size_t size = strcspn(part, "/?");
        input += size;
        if (size == 1 && part[0] == '.') {
            if (*input != '/') *write++ = '/';
        } else if (size == 2 && part[0] == '.' && part[1] == '.') {
            if (write > resolved_path) {
                while (--write > resolved_path && *write != '/') {}
            }
            if (*input != '/') *write++ = '/';
        } else {
            *write++ = '/';
            memmove(write, part, size);
            write += size;
        }
    }
    memmove(write, input, strlen(input) + 1);
    return true;
}
