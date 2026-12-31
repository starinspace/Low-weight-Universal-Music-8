/* Decode a .lum8 file to raw interleaved PCM16.
   Play it with:  ./decode_to_raw song.lum8 | aplay -f S16_LE -r 44100 -c 2  */
#include <stdio.h>
#include "lum8_api.h"

int main(int argc, char **argv) {
    if (argc != 2) { fprintf(stderr, "usage: %s file.lum8\n", argv[0]); return 2; }
    void *h = lum8_open(argv[1]);
    if (!h) { fprintf(stderr, "%s\n", lum8_error()); return 1; }
    const char *title = lum8_tag(h, "TITLE");
    fprintf(stderr, "%u Hz, %u channels, %s\n", lum8_sample_rate(h), lum8_channels(h), title ? title : "(no title)");
    int16_t buffer[4096 * 8];
    size_t n;
    while ((n = lum8_read(h, buffer, 4096)) > 0) fwrite(buffer, 2, n * lum8_channels(h), stdout);
    lum8_close(h);
    return 0;
}
