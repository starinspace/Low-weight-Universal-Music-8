/* LUM8 C API. */
#pragma once
#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32) && defined(LUM8_BUILD_DLL)
#define LUM8_API __declspec(dllexport)
#elif defined(_WIN32) && !defined(LUM8_STATIC)
#define LUM8_API __declspec(dllimport)
#else
#define LUM8_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* Each handle belongs to one caller; do not access it concurrently.
   The whole file is decoded on open. lum8_open returns NULL on failure.
   Error text lives in thread-local storage until the next API call.
   UTF-8 paths are supported on Linux. Windows uses the current code page. */
LUM8_API void *lum8_open(const char *path);
LUM8_API void *lum8_open_memory(const uint8_t *data, size_t size);
LUM8_API const char *lum8_error(void);
LUM8_API uint32_t lum8_sample_rate(void *handle);
LUM8_API uint32_t lum8_channels(void *handle);
LUM8_API uint64_t lum8_frames(void *handle);
/* Read interleaved PCM16; capacity is measured in frames, not samples. */
LUM8_API size_t lum8_read(void *handle, int16_t *output, size_t capacity_frames);
LUM8_API int lum8_seek(void *handle, uint64_t frame);
/* Tag by Vorbis comment name, for example "TITLE" or "ARTIST". NULL if absent. */
LUM8_API const char *lum8_tag(void *handle, const char *name);
/* Embedded picture. Returns NULL if there is none. */
LUM8_API const uint8_t *lum8_cover(void *handle, size_t *size, const char **mime);
LUM8_API void lum8_close(void *handle);
/* Encode a 16-bit PCM WAV file. preset: nano, low, medium, high, lossless.
   kbps <= 0 uses the preset default. Returns 1 on success, 0 on failure. */
LUM8_API int lum8_encode_wav(const char *input, const char *output, const char *preset, int kbps);

#ifdef __cplusplus
}
#endif
