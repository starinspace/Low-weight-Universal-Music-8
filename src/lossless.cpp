// Lossless codec (stream version 10): LPC up to order 32, stereo decorrelation and Rice coding.
#include "common.h"

namespace lum8 {
namespace {
// ---------------------------------------------------------------- lossless (v10): LPC + Rice, block för block
static const int LBLOCK = 4096, LORDER = 32, LSHIFT_MAX = 15;

struct BitWriter {
    Bytes b; uint64_t acc = 0; int have = 0;
    void put(uint32_t v, int n) {  // n <= 32
        acc = acc << n | (n < 32 ? v & ((1u << n) - 1) : v); have += n;
        while (have >= 8) { have -= 8; b.push_back(uint8_t(acc >> have)); }
    }
    void flush() { if (have) { b.push_back(uint8_t(acc << (8 - have))); have = 0; } }
};
struct BitReader {
    const uint8_t* p; size_t n, pos = 0; uint64_t acc = 0; int have = 0;  // bitarna ligger överst i acc
    BitReader(const uint8_t* d, size_t len) : p(d), n(len) {}
    void fill() { while (have <= 56 && pos < n) { acc |= uint64_t(p[pos++]) << (56 - have); have += 8; } }
    uint32_t get(int k) {
        if (!k) return 0;
        fill();
        if (have < k) fail("file is truncated");
        uint32_t v = acc >> (64 - k); acc <<= k; have -= k;
        return v;
    }
    uint32_t unary() {  // antal ettor före en nolla, högst 24
        fill();
        uint32_t q = ~acc ? leadingZeros(~acc) : 64;
        if (q >= 24) { get(24); return 24; }
        get(q + 1);
        return q;
    }
};

static uint32_t zig(int32_t v) { return uint32_t(v) << 1 ^ uint32_t(v >> 31); }
static int32_t unzig(uint32_t u) { return int32_t(u >> 1) ^ -int32_t(u & 1); }

static void rice(BitWriter& w, uint32_t u, int k) {
    uint32_t q = u >> k;
    if (q >= 24) { w.put(0xFFFFFF, 24); w.put(u, 32); return; }
    w.put(((1u << q) - 1) << 1, q + 1);
    w.put(u, k);
}
static uint32_t unrice(BitReader& r, int k) {
    uint32_t q = r.unary();
    if (q >= 24) return r.get(32);
    return q << k | r.get(k);
}
static int adaptiveK(uint32_t mean16) { return mean16 < 32 ? 0 : 63 - leadingZeros(mean16 >> 4); }

// Resterna kodas på det sätt som blir minst: eget k per 128 sampel, eller k som följer signalen.
static void packResidual(BitWriter& w, const vector<uint32_t>& u) {
    const size_t P = 128;
    vector<int> ks; size_t fixed = 0;
    for (size_t s = 0; s < u.size(); s += P) {
        size_t n = std::min(P, u.size() - s), best = SIZE_MAX; int bk = 0;
        uint64_t sum = 0;
        for (size_t i = 0; i < n; i++) sum += u[s + i];
        int guess = sum / n ? 63 - leadingZeros(sum / n) : 0;
        for (int k = std::max(0, guess - 2); k <= std::min(30, guess + 2); k++) {
            size_t bits = 0;
            for (size_t i = 0; i < n; i++) { uint32_t q = u[s + i] >> k; bits += q >= 24 ? 56 : q + 1 + k; }
            if (bits < best) { best = bits; bk = k; }
        }
        ks.push_back(bk); fixed += best + 5;
    }
    size_t adaptive = 0; uint32_t mean = 16 << 4;
    for (uint32_t v : u) {
        int k = adaptiveK(mean); uint32_t q = v >> k;
        adaptive += q >= 24 ? 56 : q + 1 + k;
        mean += std::min<uint32_t>(v, 1u << 24) - (mean >> 4);
    }
    bool useAdaptive = adaptive < fixed;
    w.put(useAdaptive, 1);
    mean = 16 << 4;
    for (size_t i = 0; i < u.size(); i++) {
        if (useAdaptive) { rice(w, u[i], adaptiveK(mean)); mean += std::min<uint32_t>(u[i], 1u << 24) - (mean >> 4); }
        else { if (i % P == 0) w.put(ks[i / P], 5); rice(w, u[i], ks[i / P]); }
    }
}

static inline int64_t predict(const int32_t* past, const int32_t* rc, int order, int shift) {  // rc: omvänd ordning
    int64_t acc = 0;
    for (int j = 0; j < order; j++) acc += int64_t(past[j]) * rc[j];
    return acc >> shift;
}

static void encodeChannel(BitWriter& w, const vector<int32_t>& x) {
    int n = x.size();
    bool constant = true;
    for (int i = 1; i < n; i++) if (x[i] != x[0]) { constant = false; break; }
    w.put(constant, 1);
    if (constant) { w.put(x[0], 18); return; }
    // Tukey-fönster och Levinson-Durbin; välj den ordning som beräknas ge minst fil.
    vector<double> wx(n);
    int edge = n / 4;
    for (int i = 0; i < n; i++) {
        int d = std::min(i, n - 1 - i);
        wx[i] = x[i] * (d < edge ? 0.5 - 0.5 * std::cos(M_PI * (d + 0.5) / edge) : 1.0);
    }
    int maxo = std::min(LORDER, n - 1);
    double r[LORDER + 1], a[LORDER] = {0}, prev[LORDER], best[LORDER] = {0};
    for (int k = 0; k <= maxo; k++) { double v = 0; for (int i = k; i < n; i++) v += wx[i] * wx[i - k]; r[k] = v; }
    double err = r[0] * (1 + 1e-9) + 1e-3, bestCost = 0.5 * n * std::log2(err / n + 1);
    int order = 0;
    for (int m = 0; m < maxo; m++) {
        double k = r[m + 1];
        for (int j = 0; j < m; j++) k -= a[j] * r[m - j];
        k /= err;
        std::copy(a, a + LORDER, prev);
        a[m] = k;
        for (int j = 0; j < m; j++) a[j] = prev[j] - k * prev[m - 1 - j];
        err *= std::max(1e-12, 1 - k * k);
        double cost = 0.5 * n * std::log2(err / n + 1) + (m + 1) * 32;  // 14 bitar koefficient + 18 startsampel
        if (cost < bestCost) { bestCost = cost; order = m + 1; std::copy(a, a + LORDER, best); }
    }
    w.put(order, 6);
    int shift = 0; int32_t rc[LORDER] = {0};
    if (order) {
        double top = 1e-9;
        for (int j = 0; j < order; j++) top = std::max(top, std::fabs(best[j]));
        shift = std::max(0, std::min(LSHIFT_MAX, 12 - int(std::floor(std::log2(top)))));
        w.put(shift, 4);
        double carry = 0;
        for (int j = 0; j < order; j++) {  // felet från avrundningen förs vidare till nästa koefficient
            carry += best[j] * (1 << shift);
            long q = std::max(-8192L, std::min(8191L, std::lrint(carry)));
            carry -= q; rc[order - 1 - j] = q;
            w.put(q, 14);
        }
        for (int i = 0; i < order; i++) w.put(x[i], 18);
    }
    vector<uint32_t> u(n - order);
    for (int i = order; i < n; i++) u[i - order] = zig(x[i] - int32_t(predict(&x[i - order], rc, order, shift)));
    packResidual(w, u);
}

static void decodeChannel(BitReader& r, int32_t* x, int n) {
    auto s18 = [&] { return int32_t(r.get(18) << 14) >> 14; };
    if (r.get(1)) { std::fill(x, x + n, s18()); return; }
    int order = r.get(6), shift = 0; int32_t rc[LORDER] = {0};
    if (order > LORDER || order >= n) fail("damaged block");
    if (order) {
        shift = r.get(4);
        for (int j = 0; j < order; j++) rc[order - 1 - j] = int32_t(r.get(14) << 18) >> 18;
        for (int i = 0; i < order; i++) x[i] = s18();
    }
    bool adaptive = r.get(1); uint32_t mean = 16 << 4; int k = 0;
    for (int i = order; i < n; i++) {
        uint32_t u;
        if (adaptive) { u = unrice(r, adaptiveK(mean)); mean += std::min<uint32_t>(u, 1u << 24) - (mean >> 4); }
        else { if ((i - order) % 128 == 0) k = r.get(5); u = unrice(r, k); }
        x[i] = int32_t(predict(&x[i - order], rc, order, shift)) + unzig(u);
    }
}

}  // namespace

Bytes encodeLossless(const Audio& a) {
    int ch = a.ch;
    size_t nb = (a.frames + LBLOCK - 1) / LBLOCK;
    vector<Bytes> blocks(nb);
    parallelFor(nb, [&](size_t b) {
        size_t start = b * LBLOCK, n = std::min<size_t>(LBLOCK, a.frames - start);
        auto get = [&](int c) { vector<int32_t> v(n); for (size_t i = 0; i < n; i++) v[i] = a.s[(start + i) * ch + c]; return v; };
        BitWriter out;
        if (ch != 2) for (int c = 0; c < ch; c++) encodeChannel(out, get(c));
        else {  // stereo: prova vänster, höger, mitt och skillnad; behåll det minsta paret
            vector<int32_t> v[4] = {get(0), get(1), vector<int32_t>(n), vector<int32_t>(n)};
            for (size_t i = 0; i < n; i++) { v[2][i] = (v[0][i] + v[1][i]) >> 1; v[3][i] = v[0][i] - v[1][i]; }
            BitWriter enc[4];
            for (int k = 0; k < 4; k++) encodeChannel(enc[k], v[k]);
            auto len = [&](int k) { return enc[k].b.size() * 8 + enc[k].have; };
            static const int pairs[4][2] = {{0, 1}, {0, 3}, {3, 1}, {2, 3}};
            int mode = 0;
            for (int m = 1; m < 4; m++) if (len(pairs[m][0]) + len(pairs[m][1]) < len(pairs[mode][0]) + len(pairs[mode][1])) mode = m;
            out.put(mode, 2);
            for (int k = 0; k < 2; k++) {
                BitWriter& e = enc[pairs[mode][k]];
                for (uint8_t byte : e.b) out.put(byte, 8);
                if (e.have) out.put(uint32_t(e.acc), e.have);
            }
        }
        out.flush();
        blocks[b] = std::move(out.b);
    });
    Bytes o = header(10, a, LBLOCK);
    for (auto& b : blocks) put(o, b.size(), 4);
    for (auto& b : blocks) o.insert(o.end(), b.begin(), b.end());
    return o;
}

Audio decodeLossless(const Bytes& d) {
    Audio a; a.rate = le(&d[6], 4); a.frames = le(&d[10], 4); a.ch = d[14];
    int ch = a.ch;
    size_t nb = (a.frames + LBLOCK - 1) / LBLOCK;
    if (d.size() < 17 || a.frames > d.size() * 20000ULL + (1u << 20)) fail("damaged file header");
    if (!ch || ch > 8 || le(&d[15], 2) != LBLOCK || a.frames > (1u << 30) || 17 + nb * 4 > d.size()) fail("damaged file header");
    vector<size_t> at(nb + 1, 17 + nb * 4);
    for (size_t b = 0; b < nb; b++) at[b + 1] = at[b] + le(&d[17 + b * 4], 4);
    if (at[nb] > d.size()) fail("file is truncated");
    a.s.resize(a.frames * ch);
    std::atomic<bool> bad{false};
    parallelFor(nb, [&](size_t b) {
        size_t start = b * LBLOCK; int n = std::min<size_t>(LBLOCK, a.frames - start);
        try {
            BitReader r(d.data() + at[b], at[b + 1] - at[b]);
            int mode = ch == 2 ? r.get(2) : 0;
            vector<int32_t> x(size_t(n) * ch);
            for (int c = 0; c < ch; c++) decodeChannel(r, &x[size_t(c) * n], n);
            for (int i = 0; i < n; i++) {
                if (ch == 2) {
                    int32_t p = x[i], q = x[n + i], left = p, right = q;
                    if (mode == 1) right = p - q;                                    // vänster, skillnad
                    else if (mode == 2) left = p + q;                                // skillnad, höger
                    else if (mode == 3) { left = p + ((q + (q & 1)) >> 1); right = left - q; }  // mitt, skillnad
                    a.s[(start + i) * 2] = left; a.s[(start + i) * 2 + 1] = right;
                } else for (int c = 0; c < ch; c++) a.s[(start + i) * ch + c] = x[size_t(c) * n + i];
            }
        } catch (const std::exception&) { bad = true; }
    });
    if (bad) fail("damaged block");
    return a;
}

}  // namespace lum8
