// File container (version 8): metadata followed by one codec stream. WAV helpers.
#include <fstream>
#include "common.h"

namespace lum8 {
Bytes readFile(const string& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) fail("cannot open " + p);
    return Bytes(std::istreambuf_iterator<char>(f), {});
}
void writeFile(const string& p, const Bytes& d) {
    std::ofstream f(p, std::ios::binary);
    f.write((const char*)d.data(), d.size());
    if (!f) fail("cannot write " + p);
}
static uint32_t be(const uint8_t* p, int n) { uint32_t v = 0; for (int i = 0; i < n; i++) v = v << 8 | p[i]; return v; }

vector<Block> flacBlocks(const Bytes& d, size_t* audioStart) {
    vector<Block> out; size_t pos = 0;
    if (d.size() > 10 && !memcmp(d.data(), "ID3", 3))
        pos = 10 + ((d[6] & 127) << 21 | (d[7] & 127) << 14 | (d[8] & 127) << 7 | (d[9] & 127));
    if (pos + 4 > d.size() || memcmp(&d[pos], "fLaC", 4)) return out;
    pos += 4;
    while (pos + 4 <= d.size()) {
        bool last = d[pos] & 128; int type = d[pos] & 127; size_t n = be(&d[pos + 1], 3); pos += 4;
        if (pos + n > d.size()) break;
        out.push_back({type, Bytes(d.begin() + pos, d.begin() + pos + n)});
        pos += n;
        if (last) break;
    }
    if (audioStart) *audioStart = pos;
    return out;
}

vector<std::pair<string, string>> tags(const vector<Block>& blocks) {
    vector<std::pair<string, string>> out;
    for (auto& b : blocks) {
        const Bytes& d = b.data;
        if (b.type != 4 || d.size() < 8) continue;
        size_t pos = 4 + size_t(le(d.data(), 4));
        if (pos + 4 > d.size()) continue;
        uint32_t count = le(&d[pos], 4); pos += 4;
        for (uint32_t i = 0; i < count && pos + 4 <= d.size(); i++) {
            size_t n = le(&d[pos], 4); pos += 4;
            if (n > d.size() - pos) break;
            string t(d.begin() + pos, d.begin() + pos + n); pos += n;
            size_t eq = t.find('=');
            if (eq == string::npos) continue;
            string key = t.substr(0, eq);
            for (auto& c : key) c = toupper((unsigned char)c);
            out.push_back({key, t.substr(eq + 1)});
        }
    }
    return out;
}

bool picture(const Block& b, string& mime, Bytes& image) {
    const Bytes& d = b.data;
    size_t pos = 4;
    auto next = [&](size_t& n) { if (pos + 4 > d.size()) return false; n = be(&d[pos], 4); pos += 4; return n <= d.size() - pos; };
    size_t n;
    if (b.type != 6 || !next(n)) return false;
    mime.assign(d.begin() + pos, d.begin() + pos + n); pos += n;
    if (!next(n)) return false;
    pos += n + 16;
    if (!next(n)) return false;
    image.assign(d.begin() + pos, d.begin() + pos + n);
    return true;
}

Bytes wrap(const Bytes& inner, const vector<Block>& meta) {
    Bytes m;
    for (auto& b : meta) { m.push_back(uint8_t(b.type)); put(m, uint32_t(b.data.size()), 4); m.insert(m.end(), b.data.begin(), b.data.end()); }
    Bytes o = {'L', 'U', 'M', '8', '!', 8, 0};  // version 8, no flags
    put(o, uint32_t(m.size()), 4);
    o.insert(o.end(), m.begin(), m.end());
    o.insert(o.end(), inner.begin(), inner.end());
    return o;
}

Lum unwrap(const Bytes& d) {
    if (d.size() < 11 || memcmp(d.data(), "LUM8!", 5)) fail("not a LUM8 file");
    if (d[5] != 8 || d[6] != 0) fail("this file uses an older LUM8 format; encode it again from the source");
    Lum l;
    size_t n = le(&d[7], 4), pos = 11;
    if (n > d.size() - 11) fail("damaged metadata");
    size_t end = 11 + n;
    while (pos + 5 <= end) {
        int type = d[pos]; size_t len = le(&d[pos + 1], 4); pos += 5;
        if (len > end - pos) fail("damaged metadata");
        l.meta.push_back({type, Bytes(d.begin() + pos, d.begin() + pos + len)});
        pos += len;
    }
    l.inner.assign(d.begin() + end, d.end());
    return l;
}

Bytes encodeFile(const Audio& a, const string& preset, double kbps, const vector<Block>& meta) {
    if (!a.frames || a.ch < 1 || a.ch > 8 || !a.rate) fail("empty audio or unsupported channel count");
    if (preset == "lossless") return wrap(encodeLossless(a), meta);
    double rate = preset == "nano" ? 64 : preset == "low" ? 128 : preset == "medium" ? 192 : preset == "high" ? 256 : 0;
    if (rate == 0) fail("unknown preset: " + preset + " (nano, low, medium, high, lossless)");
    return wrap(encodeLossy(a, kbps > 0 ? kbps : rate), meta);
}

Audio decodeFile(const Bytes& file) {
    Lum l = unwrap(file);
    const Bytes& d = l.inner;
    if (d.size() < 17 || memcmp(d.data(), "LUM8!", 5)) fail("damaged file");
    if (d[5] == 16) return decodeLossy(d);
    if (d[5] == 10) return decodeLossless(d);
    fail("this file uses an older LUM8 format; encode it again from the source");
}

Audio parseWav(const Bytes& d) {
    if (d.size() < 44 || memcmp(d.data(), "RIFF", 4) || memcmp(d.data() + 8, "WAVE", 4)) fail("not a WAV file");
    Audio a; size_t pos = 12; bool ok = false;
    while (pos + 8 <= d.size()) {
        uint32_t n = le(&d[pos + 4], 4);
        const uint8_t* body = d.data() + pos + 8;
        size_t avail = std::min<size_t>(n, d.size() - pos - 8);
        if (!memcmp(&d[pos], "fmt ", 4) && avail >= 16) {
            uint32_t fmt = le(body, 2);
            if ((fmt != 1 && fmt != 0xFFFE) || le(body + 14, 2) != 16) fail("only 16-bit PCM WAV is supported");
            a.ch = int(le(body + 2, 2)); a.rate = le(body + 4, 4); ok = true;
        } else if (!memcmp(&d[pos], "data", 4)) {
            if (!ok || a.ch < 1) fail("damaged WAV file");
            a.frames = avail / 2 / a.ch;
            a.s.resize(a.frames * a.ch);
            memcpy(a.s.data(), body, a.s.size() * 2);  // little-endian host
            return a;
        }
        pos += 8 + size_t(n) + (n & 1);
    }
    fail("WAV file has no audio data");
}

Bytes makeWav(const Audio& a) {
    Bytes o; uint32_t bytes = uint32_t(a.s.size() * 2);
    auto tag = [&](const char* t) { o.insert(o.end(), t, t + 4); };
    tag("RIFF"); put(o, 36 + bytes, 4); tag("WAVE"); tag("fmt "); put(o, 16, 4); put(o, 1, 2); put(o, a.ch, 2);
    put(o, a.rate, 4); put(o, a.rate * a.ch * 2, 4); put(o, a.ch * 2, 2); put(o, 16, 2); tag("data"); put(o, bytes, 4);
    size_t h = o.size(); o.resize(h + bytes);
    if (bytes) memcpy(o.data() + h, a.s.data(), bytes);
    return o;
}
}  // namespace lum8
