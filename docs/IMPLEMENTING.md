# Using LUM8 in your program

## Library

`make` builds `liblum8.so`; CMake builds `lum8codec`. The public header is `include/lum8_api.h`. It is plain C, so it can be called from C, C++, Rust, Python (ctypes) and others.

```bash
sudo make install          # header, library and tool to /usr/local
sudo ldconfig
cc player.c -llum8 -o player
```

## Decoding

```c
#include <lum8_api.h>

void *h = lum8_open("song.lum8");              /* or lum8_open_memory(data, size) */
if (!h) { puts(lum8_error()); return 1; }

uint32_t rate = lum8_sample_rate(h);
uint32_t channels = lum8_channels(h);
uint64_t total = lum8_frames(h);               /* for the duration display */

int16_t buffer[4096 * 8];
size_t got;
while ((got = lum8_read(h, buffer, 4096)) > 0)
    send_to_audio_device(buffer, got, rate, channels);

lum8_close(h);
```

- `lum8_read` returns interleaved signed 16-bit samples and counts **frames**.
- `lum8_seek(h, frame)` is immediate, because the file is already decoded.
- `lum8_tag(h, "TITLE")` returns a tag or `NULL` (see [METADATA.md](METADATA.md)).
- `lum8_cover(h, &size, &mime)` returns the embedded picture or `NULL`.
- Opening decodes the whole file using all cores. Do it off the UI thread and allow for about 10 MB of PCM per minute of stereo audio, plus working memory.

A complete program is in `examples/decode_to_raw.c`.

## Encoding

```c
if (!lum8_encode_wav("in.wav", "out.lum8", "high", 0))
    puts(lum8_error());
```

The library takes 16-bit PCM WAV. For other formats, convert first (for example with `ffmpeg`) or use the `lum8` tool, which also copies FLAC tags and cover art.

## Python example

```python
import ctypes as C
lib = C.CDLL("./liblum8.so")
lib.lum8_open.restype = C.c_void_p
lib.lum8_frames.argtypes = lib.lum8_channels.argtypes = lib.lum8_close.argtypes = [C.c_void_p]
lib.lum8_frames.restype = C.c_uint64
lib.lum8_read.argtypes = [C.c_void_p, C.c_void_p, C.c_size_t]
lib.lum8_read.restype = C.c_size_t

h = lib.lum8_open(b"song.lum8")
frames, channels = lib.lum8_frames(h), lib.lum8_channels(h)
pcm = (C.c_int16 * (frames * channels))()
lib.lum8_read(h, pcm, frames)
lib.lum8_close(h)
```

## Source layout

| Path | Contents |
|---|---|
| `include/lum8_api.h` | Public C API |
| `src/lossy.cpp` | Lossy encoder and decoder |
| `src/lossless.cpp` | Lossless encoder and decoder |
| `src/container.cpp` | File container, tags, WAV helpers |
| `src/api.cpp` | C API |
| `cli/` | Command line tool |
| `examples/` | Small decoder program |

## Version compatibility

The function names of the 5.x C++ API (`lum8_open`, `lum8_read`, `lum8_seek`, `lum8_close`, `lum8_encode_wav`) are kept. The last argument of `lum8_encode_wav` is now the bitrate (0 for the default) instead of an optimise flag, and 5.x files are not supported.
