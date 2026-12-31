// C API on top of the codec.
#include "../include/lum8_api.h"
#include "common.h"

using namespace lum8;
namespace {
struct Handle {
    Audio audio;
    size_t pos = 0;
    vector<std::pair<string, string>> tags;
    Bytes cover;
    string mime;
};
thread_local string lastError;

void* open(const Bytes& file) {
    std::unique_ptr<Handle> h(new Handle);
    h->audio = decodeFile(file);
    Lum l = unwrap(file);
    h->tags = tags(l.meta);
    for (auto& b : l.meta) if (picture(b, h->mime, h->cover)) break;
    return h.release();
}
}  // namespace

extern "C" {
void* lum8_open(const char* path) {
    lastError.clear();
    try { if (!path) fail("null path"); return open(readFile(path)); }
    catch (const std::exception& e) { lastError = e.what(); return nullptr; }
}
void* lum8_open_memory(const uint8_t* data, size_t size) {
    lastError.clear();
    try { if (!data) fail("null data"); return open(Bytes(data, data + size)); }
    catch (const std::exception& e) { lastError = e.what(); return nullptr; }
}
const char* lum8_error(void) { return lastError.c_str(); }
uint32_t lum8_sample_rate(void* h) { return h ? static_cast<Handle*>(h)->audio.rate : 0; }
uint32_t lum8_channels(void* h) { return h ? static_cast<Handle*>(h)->audio.ch : 0; }
uint64_t lum8_frames(void* h) { return h ? static_cast<Handle*>(h)->audio.frames : 0; }
size_t lum8_read(void* h, int16_t* out, size_t capacity) {
    if (!h || !out) return 0;
    Handle& q = *static_cast<Handle*>(h);
    size_t n = std::min(capacity, q.audio.frames - q.pos);
    std::copy_n(q.audio.s.data() + q.pos * q.audio.ch, n * q.audio.ch, out);
    q.pos += n;
    return n;
}
int lum8_seek(void* h, uint64_t frame) {
    if (!h || frame > lum8_frames(h)) return 0;
    static_cast<Handle*>(h)->pos = size_t(frame);
    return 1;
}
const char* lum8_tag(void* h, const char* name) {
    if (!h || !name) return nullptr;
    string key = name;
    for (auto& c : key) c = char(toupper((unsigned char)c));
    for (auto& t : static_cast<Handle*>(h)->tags) if (t.first == key) return t.second.c_str();
    return nullptr;
}
const uint8_t* lum8_cover(void* h, size_t* size, const char** mime) {
    if (!h || static_cast<Handle*>(h)->cover.empty()) return nullptr;
    Handle& q = *static_cast<Handle*>(h);
    if (size) *size = q.cover.size();
    if (mime) *mime = q.mime.c_str();
    return q.cover.data();
}
void lum8_close(void* h) { delete static_cast<Handle*>(h); }
int lum8_encode_wav(const char* input, const char* output, const char* preset, int kbps) {
    lastError.clear();
    try {
        if (!input || !output || !preset) fail("null argument");
        writeFile(output, encodeFile(parseWav(readFile(input)), preset, kbps, {}));
        return 1;
    } catch (const std::exception& e) { lastError = e.what(); return 0; }
}
}
