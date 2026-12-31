// Shared helpers. Internal header, not part of the public API.
#pragma once
#ifndef _USE_MATH_DEFINES
#define _USE_MATH_DEFINES
#endif
#include <algorithm>
#include <atomic>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstring>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace lum8 {
using std::string;
using std::vector;
typedef vector<uint8_t> Bytes;

[[noreturn]] inline void fail(const string& m) { throw std::runtime_error(m); }

struct Audio { uint32_t rate = 0; int ch = 0; size_t frames = 0; vector<int16_t> s; };  // s: interleaved

inline uint32_t le(const uint8_t* p, int n) { uint32_t v = 0; for (int i = 0; i < n; i++) v |= uint32_t(p[i]) << (8 * i); return v; }
inline void put(Bytes& b, uint32_t v, int n) { for (int i = 0; i < n; i++) b.push_back(uint8_t(v >> (8 * i))); }
inline int clamp16(int v) { return std::max(-32768, std::min(32767, v)); }

inline int leadingZeros(uint64_t v) {  // v != 0
#if defined(__GNUC__) || defined(__clang__)
    return __builtin_clzll(v);
#else
    int n = 0;
    while (!(v & (1ULL << 63))) { v <<= 1; n++; }
    return n;
#endif
}

// Runs fn(0..n-1) on all cores. An exception in a worker is rethrown in the caller.
inline void parallelFor(size_t n, const std::function<void(size_t)>& fn) {
    unsigned t = std::max(1u, std::thread::hardware_concurrency());
    t = unsigned(std::min<size_t>(t, n));
    std::atomic<size_t> next{0};
    std::exception_ptr error;
    std::mutex guard;
    auto work = [&] {
        try { for (size_t k; (k = next++) < n;) fn(k); }
        catch (...) { std::lock_guard<std::mutex> lock(guard); error = std::current_exception(); next = n; }
    };
    vector<std::thread> pool;
    for (unsigned i = 1; i < t; i++) pool.emplace_back(work);
    work();
    for (auto& th : pool) th.join();
    if (error) std::rethrow_exception(error);
}

// Common 17-byte stream header: "LUM8!", version, sample rate, frames, channels, block size.
inline Bytes header(int version, const Audio& a, int block) {
    Bytes o = {'L', 'U', 'M', '8', '!'};
    o.push_back(uint8_t(version)); put(o, a.rate, 4); put(o, uint32_t(a.frames), 4); o.push_back(uint8_t(a.ch)); put(o, block, 2);
    return o;
}

Bytes encodeLossy(const Audio& a, double kbps);
Audio decodeLossy(const Bytes& stream);
Bytes encodeLossless(const Audio& a);
Audio decodeLossless(const Bytes& stream);

// Container with metadata (FLAC VORBIS_COMMENT and PICTURE blocks).
struct Block { int type; Bytes data; };
struct Lum { Bytes inner; vector<Block> meta; };
Bytes wrap(const Bytes& inner, const vector<Block>& meta);
Lum unwrap(const Bytes& file);
vector<Block> flacBlocks(const Bytes& flac, size_t* audioStart = nullptr);
vector<std::pair<string, string>> tags(const vector<Block>& blocks);
bool picture(const Block& block, string& mime, Bytes& image);

// preset: nano, low, medium, high, lossless. kbps <= 0 selects the preset default.
Bytes encodeFile(const Audio& a, const string& preset, double kbps, const vector<Block>& meta);
Audio decodeFile(const Bytes& file);
Audio parseWav(const Bytes& data);
Bytes makeWav(const Audio& a);
Bytes readFile(const string& path);
void writeFile(const string& path, const Bytes& data);
}  // namespace lum8
