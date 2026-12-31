// Lossy codec (stream version 16), used by the nano, low, medium and high presets.
// MDCT with block switching, psychoacoustic bit allocation, context-adaptive rANS, constant-quality VBR.
#include "common.h"

namespace lum8 {
namespace {
static const int HOP = 1024;
typedef std::complex<double> C;
static void fft(vector<C>& a, const vector<C>& w) {
    size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; i++) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) for (size_t i = 0; i < n; i += len) for (size_t k = 0; k < len / 2; k++) {
        C u = a[i + k], v = a[i + k + len / 2] * w[k * (n / len)];
        a[i + k] = u + v; a[i + k + len / 2] = u - v;
    }
}

static vector<int> bandEdges() {  // smala band i basen, breda i diskanten, ungefär som hörseln
    vector<int> e = {0};
    while (e.back() < HOP) e.push_back(std::min(HOP, e.back() + std::max(4, int(e.back() * 0.14))));
    return e;
}

static double sfValue(int sf) { return std::pow(2.0, sf / 2.0); }  // steg om 3 dB
struct Prob { uint16_t fast = 32768, slow = 32768; };
static inline uint32_t mix(const Prob& p) { return std::max(32u, std::min(65503u, (uint32_t(p.fast) + p.slow) >> 1)); }  // sannolikheten för noll
static inline void adapt(Prob& p, int b) {
    if (!b) { p.fast += (65535 - p.fast) >> 4; p.slow += (65535 - p.slow) >> 7; }
    else { p.fast -= p.fast >> 4; p.slow -= p.slow >> 7; }
}
static inline int context13(int k, int expect, int near, int old) { return (((k < 32 ? 0 : k < 200 ? 1 : 2) * 14 + expect) * 4 + near) * 3 + old; }
// ---------------------------------------------------------------- low v15: MDCT, hörselmodell, rANS, korta block, VBR
struct RansEnc {
    vector<std::pair<uint16_t, uint16_t>> syms;  // (start, frekvens), kodas baklänges
    void bit(Prob& p, int b) {
        uint32_t f0 = mix(p);
        syms.push_back(b ? std::make_pair(uint16_t(f0), uint16_t(65536 - f0)) : std::make_pair(uint16_t(0), uint16_t(f0)));
        adapt(p, b);
    }
    void raw(uint32_t v, int n) { for (int i = n - 1; i >= 0; i--) syms.push_back({uint16_t((v >> i) & 1 ? 32768 : 0), uint16_t(32768)}); }
    Bytes finish() const {
        uint32_t x = 1u << 23;
        Bytes out;
        for (size_t i = syms.size(); i-- > 0;) {
            uint32_t start = syms[i].first, freq = syms[i].second;
            while (x >= (freq << 15)) { out.push_back(x & 255); x >>= 8; }
            x = ((x / freq) << 16) + x % freq + start;
        }
        for (int i = 0; i < 4; i++) { out.push_back(x & 255); x >>= 8; }
        std::reverse(out.begin(), out.end());
        return out;
    }
};
struct RansDec {
    const uint8_t* p; size_t n, pos = 0; uint32_t x = 0;
    RansDec(const uint8_t* d, size_t len) : p(d), n(len) { for (int i = 0; i < 4; i++) x = x << 8 | next(); }
    uint32_t next() { return pos < n ? p[pos++] : 0; }
    int step(uint32_t f0) {
        uint32_t c = x & 0xFFFF; int b = c >= f0;
        x = (b ? 65536 - f0 : f0) * (x >> 16) + c - (b ? f0 : 0);
        while (x < (1u << 23)) x = x << 8 | next();
        return b;
    }
    int bit(Prob& pr) { int b = step(mix(pr)); adapt(pr, b); return b; }
    uint32_t raw(int cnt) { uint32_t v = 0; while (cnt--) v = v << 1 | step(32768); return v; }
};
struct Sym {
    Prob zero, sign, more[14];
    void put(RansEnc& e, int v) {
        e.bit(zero, v != 0);
        if (!v) return;
        e.bit(sign, v < 0);
        int m = std::abs(v) - 1;
        for (int i = 0; i < 14; i++) { e.bit(more[i], m > i); if (m <= i) return; }
        e.raw(m - 14, 16);
    }
    int get(RansDec& d) {
        if (!d.bit(zero)) return 0;
        int neg = d.bit(sign), m = 0;
        while (m < 14 && d.bit(more[m])) m++;
        if (m == 14) m += d.raw(16);
        return neg ? -(m + 1) : m + 1;
    }
    double bits(int mag) const {
        static float table[1025];
        static const bool ready = [] { for (int i = 1; i <= 1024; i++) table[i] = -std::log2(i / 1024.0f); return true; }();
        (void)ready;
        auto cost = [](const Prob& p, int b) { uint32_t q = mix(p); return table[std::max(1u, (b ? 65536 - q : q) >> 6)]; };
        if (!mag) return cost(zero, 0);
        double total = cost(zero, 1) + 1;
        for (int i = 0; i < 14 && i < mag; i++) total += cost(more[i], mag - 1 > i);
        return total;
    }
};
struct Models15 { Sym energy[64], tone[4], coef[3 * 14 * 4 * 3]; };

struct Lapped {  // ortonormal MDCT med valfri längd (n koefficienter, 2n sampel)
    int n; vector<C> fw, iw, pre, post, ipre, ipost, fpre, fpost, twiddle; vector<int> rev;
    void tables() {
        const int m = n / 2;
        for (int j = 0; j < m; j++) { fpre.push_back(std::polar(1.0, -M_PI * (4 * j + 1) / (4.0 * n))); fpost.push_back(std::polar(1.0, -M_PI * j / n)); }
        for (int len = 2; len <= m; len <<= 1) for (int k = 0; k < len / 2; k++) twiddle.push_back(std::polar(1.0, -2 * M_PI * k / len));
        rev.assign(m, 0);
        for (int i = 1, j = 0; i < m; i++) {
            int bit = m >> 1;
            for (; j & bit; bit >>= 1) j ^= bit;
            j ^= bit; rev[i] = j;
        }
    }
    explicit Lapped(int n_) : n(n_), fw(n_), iw(n_), pre(2 * n_), post(n_), ipre(n_), ipost(2 * n_) {
        double n0 = 0.5 + n / 2.0;
        for (int k = 0; k < n; k++) { fw[k] = std::polar(1.0, -M_PI * k / n); iw[k] = std::conj(fw[k]); post[k] = std::polar(1.0, -M_PI * n0 * (k + 0.5) / n); ipre[k] = std::polar(1.0, M_PI * n0 * k / n); }
        for (int i = 0; i < 2 * n; i++) { pre[i] = std::polar(1.0, -M_PI * i / (2 * n)); ipost[i] = std::polar(1.0, M_PI * (i + n0) / (2 * n)); }
        tables();
    }
    void forward(const double* x, double* X) const {
        vector<C> a(2 * n);
        for (int i = 0; i < 2 * n; i++) a[i] = x[i] * pre[i];
        fft(a, fw);
        for (int k = 0; k < n; k++) X[k] = (a[k] * post[k]).real() * std::sqrt(2.0 / n);
    }
    void inverse(const double* X, double* y) const {  // DCT-IV via n/2 komplexa punkter, sedan utvikning
        const int m = n / 2;
        C z[HOP / 2];
        double u[HOP];
        for (int j = 0; j < m; j++) {
            double re = X[2 * j], im = X[n - 1 - 2 * j];
            z[rev[j]] = C(re * fpre[j].real() - im * fpre[j].imag(), re * fpre[j].imag() + im * fpre[j].real());
        }
        for (int len = 2, at = 0; len <= m; at += len / 2, len <<= 1)
            for (int i = 0; i < m; i += len) for (int k = 0; k < len / 2; k++) {
                C w = twiddle[at + k], t = z[i + k + len / 2];
                C v(t.real() * w.real() - t.imag() * w.imag(), t.real() * w.imag() + t.imag() * w.real());
                z[i + k + len / 2] = z[i + k] - v; z[i + k] += v;
            }
        const double scale = std::sqrt(2.0 / n);
        for (int j = 0; j < m; j++) {
            C w = z[j] * fpost[j];
            u[2 * j] = w.real() * scale; u[n - 1 - 2 * j] = -w.imag() * scale;
        }
        for (int i = 0; i < m; i++) { y[i] = u[i + m]; y[3 * m + i] = -u[i]; }
        for (int i = m; i < 3 * m; i++) y[i] = -u[3 * m - 1 - i];
    }
};
static const int SHORT = 128, EDGE = 448;  // åtta korta block mitt i det långa fönstret

static void longWindow(bool leftShort, bool rightShort, double* w) {
    for (int i = 0; i < HOP; i++) {
        auto side = [&](bool sh) {
            if (!sh) return std::sin(M_PI * (i + 0.5) / (2 * HOP));
            return i < EDGE ? 0.0 : i < EDGE + SHORT ? std::sin(M_PI * (i - EDGE + 0.5) / (2 * SHORT)) : 1.0;
        };
        w[i] = side(leftShort); w[2 * HOP - 1 - i] = side(rightShort);
    }
}
struct Windows {  // alla fyra långa fönsterformer och det korta, färdigräknade
    double longs[4][2 * HOP], shorts[2 * SHORT];
    Windows() {
        for (int k = 0; k < 4; k++) longWindow(k & 2, k & 1, longs[k]);
        for (int i = 0; i < 2 * SHORT; i++) shorts[i] = std::sin(M_PI * (i + 0.5) / (2 * SHORT));
    }
};
static const Windows& windows() { static const Windows w; return w; }

// Ett block: ett långt fönster, eller åtta korta vars koefficienter flätas ihop efter frekvens.
static void analyse(const vector<double>& x, long f, bool isShort, bool prevShort, bool nextShort, const Lapped& lt, const Lapped& st, double* X) {
    auto at = [&](long i) { return i >= 0 && i < long(x.size()) ? x[i] : 0.0; };
    long base = f * HOP - HOP;
    if (!isShort) {
        double w[2 * HOP], in[2 * HOP];
        longWindow(prevShort, nextShort, w);
        for (int i = 0; i < 2 * HOP; i++) in[i] = at(base + i) * w[i];
        lt.forward(in, X);
    } else for (int k = 0; k < 8; k++) {
        double in[2 * SHORT], out[SHORT];
        for (int i = 0; i < 2 * SHORT; i++) in[i] = at(base + EDGE + k * SHORT + i) * std::sin(M_PI * (i + 0.5) / (2 * SHORT));
        st.forward(in, out);
        for (int j = 0; j < SHORT; j++) X[j * 8 + k] = out[j];
    }
}
static void synthesise(const double* X, long f, bool isShort, bool prevShort, bool nextShort, const Lapped& lt, const Lapped& st, vector<double>& y) {
    long base = f * HOP - HOP, size = long(y.size());
    auto add = [&](long at, const double* out, const double* w, int count) {
        for (long i = std::max(0L, -at); i < std::min<long>(count, size - at); i++) y[at + i] += out[i] * w[i];
    };
    const Windows& win = windows();
    double out[2 * HOP];
    if (!isShort) {
        lt.inverse(X, out);
        add(base, out, win.longs[(prevShort ? 2 : 0) + (nextShort ? 1 : 0)], 2 * HOP);
    } else for (int k = 0; k < 8; k++) {
        double in[SHORT];
        for (int j = 0; j < SHORT; j++) in[j] = X[j * 8 + k];
        st.inverse(in, out);
        add(base + EDGE + k * SHORT, out, win.shorts, 2 * SHORT);
    }
}

// Hörselmodellen. Allt i heltal (enhet: en fjärdedels fördubbling av amplituden, 1,5 dB),
// så att kodare och avkodare alltid räknar fram exakt samma steg.
struct Psy {
    vector<int> edges, ath, spread, ear, widths;  // spread[i * nb + j]: dämpning från band j till band i
    int nb, off;  // off: sparar styrkor ned till 1/16 (förskjutning 8), så att svag diskant inte försvinner
    explicit Psy(double rate) : edges(bandEdges()), nb(edges.size() - 1), off(8) {
        vector<double> z(nb);
        ath.resize(nb); spread.resize(nb * nb); ear.resize(nb); widths.resize(nb * nb);
        for (int b = 0; b < nb; b++) {
            double f = std::max(20.0, (edges[b] + edges[b + 1]) * 0.25 * rate / HOP);
            z[b] = 13 * std::atan(0.00076 * f) + 3.5 * std::atan(std::pow(f / 7500, 2));
            double k = f / 1000, db = 3.64 * std::pow(k, -0.8) - 6.5 * std::exp(-0.6 * (k - 3.3) * (k - 3.3)) + 0.001 * k * k * k * k;
            ath[b] = std::lrint((std::min(db, 50.0) - 6) / 1.505);  // full skala räknas som ca 96 dB
            // örat är känsligast runt 2-5 kHz: finare steg där, grövre längst upp och längst ner
            double weight = k < 0.2 ? 1.6 : k < 1 ? 1.0 : k < 6 ? 0.8 : k < 11 ? 1.2 : k < 16 ? 1.6 : 2.5;
            {  // mjuk kurva mellan hållpunkter, inga trappsteg
                static const double at[7][2] = {{0.1, 1.6}, {0.5, 1.0}, {3, 0.8}, {8, 1.2}, {13, 1.55}, {18, 1.9}, {22, 2.1}};
                int i = 0;
                while (i < 5 && k > at[i + 1][0]) i++;
                double t = std::max(0.0, std::min(1.0, std::log(k / at[i][0]) / std::log(at[i + 1][0] / at[i][0])));
                weight = at[i][1] * std::pow(at[i + 1][1] / at[i][1], t);
            }
            ear[b] = std::lrint(4 * std::log2(weight));
        }
        for (int i = 0; i < nb; i++) for (int j = 0; j < nb; j++) {
            spread[i * nb + j] = std::lrint((z[i] >= z[j] ? 12 * (z[i] - z[j]) : 26 * (z[j] - z[i])) / 1.505);
            widths[i * nb + j] = std::lrint(2 * std::log2(double(edges[j + 1] - edges[j]) / (edges[i + 1] - edges[i])));
        }
    }
    // energy: bandens styrka (3 dB-steg). tone: 0 = brusigt, 3 = rena toner, för fyra frekvensområden.
    void steps(const uint8_t* energy, const int* tone, int* step) const {
        int total[64], quarter[64];
        for (int j = 0; j < nb; j++) { total[j] = (energy[j] - off) * 2; quarter[j] = 4 + 2 * tone[std::min(3, j * 4 / nb)]; }  // toner döljer sämre än brus
        for (int i = 0; i < nb; i++) {
            int mask = ath[i];
            for (int j = 0; j < nb; j++) mask = std::max(mask, total[j] + widths[i * nb + j] - spread[i * nb + j] - quarter[j]);
            // hälften efter tröskeln, hälften efter styrkan, plus örats känslighet
            step[i] = ((4 * mask + 4 * total[i] + 8) >> 4) + ear[i];
        }
    }
};
static double stepValue(int step, int global) { return std::pow(2.0, (4 * step + global) / 16.0); }
static int expect15(int energy, int step, int global) { return std::max(0, std::min(13, ((energy * 8 - 4 * step - global) >> 3) + 7)); }

struct Track { vector<double> X; vector<uint8_t> energy, tone; vector<int> step; };  // en kanal
static const size_t SEGMENT = 512;  // ca 12 s: oberoende avsnitt, så att alla kärnor kan hjälpas åt

static Bytes codeTrack(const Track& t, size_t first, size_t last, const Psy& psy, int global, std::atomic<bool>& overflow) {
    int nb = psy.nb;
    RansEnc e;
    std::unique_ptr<Models15> m(new Models15);
    vector<int> before(HOP + 1, 0), now(HOP + 1, 0);
    for (size_t f = first; f < last; f++) {
        const uint8_t* en = &t.energy[f * nb];
        int tone[4];
        for (int i = 0; i < 4; i++) { tone[i] = t.tone[f * 4 + i]; m->tone[i].put(e, tone[i] - (f > first ? t.tone[(f - 1) * 4 + i] : 0)); }
        for (int b = 0; b < nb; b++) m->energy[std::min(b, 63)].put(e, int(en[b]) - (f > first ? t.energy[(f - 1) * nb + b] : 0));
        const int* step = &t.step[f * nb];
        int p1 = 0, p2 = 0;
        for (int b = 0; b < nb; b++) {
            double width = stepValue(step[b], global);
            int expect = expect15(en[b] - psy.off, step[b], global);
            for (int k = psy.edges[b]; k < psy.edges[b + 1]; k++) {
                double v = std::fabs(t.X[f * HOP + k]) / width;
                int near = std::min(3, p1 + p2), old = std::min(2, before[k] + before[std::min(HOP - 1, k + 1)]);
                Sym& model = m->coef[context13(k, expect, near, old)];
                if (v > 30000) overflow = true;
                int top = int(std::min(30000.0, v + 0.5)), a = top;
                if (top > 0) {
                    double best = 1e30;
                    for (int c = std::max(0, top - 1); c <= top; c++) {
                        double cost = (v - c) * (v - c) + 0.08 * model.bits(c);
                        if (cost < best) { best = cost; a = c; }
                    }
                }
                model.put(e, t.X[f * HOP + k] < 0 ? -a : a);
                now[k] = a; p2 = p1; p1 = std::min(2, a);
            }
        }
        before = now;
    }
    return e.finish();
}

// Anslag: ett kort avsnitt som är mycket starkare än det närmast före.
static vector<uint8_t> findAttacks(const vector<double>& x, size_t nf) {
    vector<uint8_t> isShort(nf, 0);
    auto power = [&](long i0) {
        double e = 0;
        for (long i = std::max(1L, i0); i < std::min(long(x.size()), i0 + SHORT); i++) { double d = x[i] - x[i - 1]; e += d * d; }
        return e;
    };
    for (size_t f = 0; f < nf; f++) {
        long from = long(f) * HOP - HOP + EDGE;
        double p[12];
        for (int k = 0; k < 12; k++) p[k] = power(from + (k - 3) * SHORT);
        for (int k = 3; k < 12; k++) {
            double before = (p[k - 1] + p[k - 2] + p[k - 3]) / 3;
            if (p[k] > 8 * before + SHORT * 2000.0) isShort[f] = 1;
        }
    }
    return isShort;
}

static Bytes encodeLow(const Audio& a, double kbps) {
    int ch = a.ch;
    size_t nf = a.frames / HOP + 2;
    vector<vector<double>> sig(ch, vector<double>(a.frames));
    for (size_t i = 0; i < a.frames; i++) {
        if (ch == 2) { sig[0][i] = (a.s[i * 2] + a.s[i * 2 + 1]) * 0.5; sig[1][i] = (a.s[i * 2] - a.s[i * 2 + 1]) * 0.5; }
        else for (int c = 0; c < ch; c++) sig[c][i] = a.s[i * ch + c];
    }
    vector<uint8_t> isShort = findAttacks(sig[0], nf);
    Psy psy(a.rate);
    int nb = psy.nb;
    Lapped lt(HOP), st(SHORT);
    vector<Track> tracks(ch);
    for (auto& t : tracks) { t.X.assign(nf * HOP, 0); t.energy.assign(nf * nb, 0); t.tone.assign(nf * 4, 0); }
    parallelFor(ch * nf, [&](size_t j) {
        size_t c = j / nf, f = j % nf;
        double* X = &tracks[c].X[f * HOP];
        analyse(sig[c], f, isShort[f], f && isShort[f - 1], f + 1 < nf && isShort[f + 1], lt, st, X);
        for (int b = 0; b < nb; b++) {
            double e = 0;
            for (int k = psy.edges[b]; k < psy.edges[b + 1]; k++) e += X[k] * X[k];
            tracks[c].energy[f * nb + b] = std::max(0.0, std::min(68.0, std::round(2 * std::log2(std::sqrt(e / (psy.edges[b + 1] - psy.edges[b])) + 1e-9)) + psy.off));
        }
        for (int g = 0; g < 4; g++) {  // spektral flathet avgör om området är tonalt eller brusigt
            int from = psy.edges[(g * nb + 3) / 4], to = psy.edges[((g + 1) * nb + 3) / 4];
            double sum = 0, logs = 0; int count = 0;
            for (int k = from; k + 8 <= to; k += 8) {
                double s8 = 0, l8 = 0;
                for (int i = 0; i < 8; i++) { double v = X[k + i] * X[k + i] + 1e-3; s8 += v; l8 += std::log(v); }
                sum += 1; logs += l8 / 8 - std::log(s8 / 8); count++;
            }
            double flat = count ? -logs / sum * 4.343 : 0;  // dB under platt spektrum
            tracks[c].tone[f * 4 + g] = std::max(0, std::min(3, int((flat - 3) / 2.5)));
        }
    });
    for (auto& t : tracks) {
        t.step.assign(nf * nb, 0);
        parallelFor(nf, [&](size_t f) {
            int tone[4];
            for (int i = 0; i < 4; i++) tone[i] = t.tone[f * 4 + i];
            psy.steps(&t.energy[f * nb], tone, &t.step[f * nb]);
        });
    }
    size_t nseg = (nf + SEGMENT - 1) / SEGMENT;
    vector<Bytes> streams(ch * nseg);
    size_t flagBytes = (nf + 7) / 8;
    auto build = [&](int global) {
        std::atomic<bool> overflow{false};
        parallelFor(ch * nseg, [&](size_t j) {
            size_t c = j / nseg, first = j % nseg * SEGMENT;
            streams[j] = codeTrack(tracks[c], first, std::min(nf, first + SEGMENT), psy, global, overflow);
        });
        size_t n = 23 + 4 * streams.size() + flagBytes;
        for (auto& s : streams) n += s.size();
        return overflow ? size_t(-1) : n;
    };
    // VBR: samma hörselkvalitet i hela låten, bitarna hamnar där de behövs. Söker nivån som ger rätt snitt.
    size_t wanted = size_t(kbps * 125 * a.frames / a.rate);
    // Storlekens logaritm faller nästan rakt med nivån, så den gissas fram med få försök.
    // lo ger för stor fil, hi ger för liten eller lagom.
    int lo = -400, hi = 520, level = -16;
    double slope = -0.035, lastY = 0; int lastX = 0; bool have = false;
    const double goalLog = std::log(double(wanted));
    for (int it = 0; it < 14 && hi - lo > 1; it++) {
        size_t size = build(level);
        if (size > wanted) lo = level; else hi = level;
        if (size != size_t(-1)) {
            double y = std::log(double(size));
            if (have && level != lastX) slope = std::min(-0.005, (y - lastY) / (level - lastX));
            lastX = level; lastY = y; have = true;
            if (size <= wanted && size > wanted * 0.985) { hi = level; break; }
        }
        int next = have ? lastX + int(std::lrint((goalLog - lastY) / slope)) : level + 40;
        level = next > lo && next < hi ? next : (lo + hi) >> 1;
    }
    build(hi);
    Bytes o = header(16, a, HOP);
    put(o, uint16_t(int16_t(hi)), 2);
    put(o, flagBytes, 4);
    for (size_t i = 0; i < flagBytes; i++) {
        uint8_t v = 0;
        for (int k = 0; k < 8 && i * 8 + k < nf; k++) v |= isShort[i * 8 + k] << k;
        o.push_back(v);
    }
    for (auto& s : streams) put(o, s.size(), 4);
    for (auto& s : streams) o.insert(o.end(), s.begin(), s.end());
    return o;
}

static Audio decodeLow(const Bytes& d) {
    Audio a; a.rate = le(&d[6], 4); a.frames = le(&d[10], 4); a.ch = d[14];
    int ch = a.ch, global = int16_t(le(&d[17], 2));
    size_t flagBytes = le(&d[19], 4), nf = a.frames / HOP + 2;
    size_t seg = SEGMENT, nseg = (nf + seg - 1) / seg, count = ch * nseg;
    if (a.frames > d.size() * 20000ULL + (1u << 20)) fail("damaged file header");
    if (!ch || ch > 8 || le(&d[15], 2) != HOP || a.frames > (1u << 28) || !a.rate || flagBytes != (nf + 7) / 8 || d.size() < 23 + flagBytes + 4 * count) fail("damaged file header");
    size_t head = 23 + flagBytes;
    vector<uint8_t> isShort(nf);
    for (size_t f = 0; f < nf; f++) isShort[f] = (d[23 + f / 8] >> (f % 8)) & 1;
    vector<size_t> at(count + 1, head + 4 * count);
    for (size_t j = 0; j < count; j++) at[j + 1] = at[j] + le(&d[head + 4 * j], 4);
    if (at[count] > d.size()) fail("file is truncated");
    Psy psy(a.rate);
    int nb = psy.nb;
    Lapped lt(HOP), st(SHORT);
    vector<vector<double>> y(ch, vector<double>(a.frames, 0)), spectra(ch, vector<double>(nf * HOP, 0));
    parallelFor(count, [&](size_t j) {
        size_t c = j / nseg, first = j % nseg * seg;
        RansDec r(d.data() + at[j], at[j + 1] - at[j]);
        std::unique_ptr<Models15> m(new Models15);
        vector<uint8_t> en(nb, 0);
        vector<int> before(HOP + 1, 0), now(HOP + 1, 0), step(nb);
        int tone[4] = {0, 0, 0, 0};
        for (size_t f = first; f < std::min(nf, first + seg); f++) {
            double* X = &spectra[c][f * HOP];
            for (int i = 0; i < 4; i++) tone[i] = std::max(0, std::min(3, tone[i] + m->tone[i].get(r)));
            for (int b = 0; b < nb; b++) en[b] = std::max(0, std::min(68, en[b] + m->energy[std::min(b, 63)].get(r)));
            psy.steps(en.data(), tone, step.data());
            uint32_t seed = uint32_t(c * nf + f) * 2654435761u + 1;
            int p1 = 0, p2 = 0;
            double fill[64], level[64];  // brusets styrka per band, och dess logaritm (för mjuka övergångar)
            for (int b = 0; b < nb; b++) {
                double width = stepValue(step[b], global), have = 0; int zeros = 0, n = psy.edges[b + 1] - psy.edges[b];
                int expect = expect15(en[b] - psy.off, step[b], global);
                for (int k = psy.edges[b]; k < psy.edges[b + 1]; k++) {
                    int near = std::min(3, p1 + p2), old = std::min(2, before[k] + before[std::min(HOP - 1, k + 1)]);
                    int v = m->coef[context13(k, expect, near, old)].get(r), mag = std::abs(v);
                    now[k] = mag; p2 = p1; p1 = std::min(2, mag);
                    X[k] = v * width; have += X[k] * X[k]; zeros += !v;
                }
                fill[b] = -1;  // -1: inget att fylla
                if (zeros && en[b]) {
                    double rms = sfValue(en[b] - psy.off), want = std::sqrt(std::max(0.0, rms * rms * n - have) / zeros);
                    // I diskanten behålls bandets fulla styrka; längre ner dämpas utfyllnaden.
                    bool high = psy.edges[b] * a.rate / (2.0 * HOP) > 14000;
                    fill[b] = have == 0 ? std::min(rms, width) : std::min(want, width * (high ? 0.7 : 0.5));
                }
                level[b] = std::log(std::max(fill[b], 0.0) + 1e-6);
            }
            // Alla frekvenser finns kvar: tomma värden fylls, med glidande styrka mellan bandens mittpunkter.
            for (int b = 0; b < nb; b++) {
                if (fill[b] < 0) continue;
                double centre = (psy.edges[b] + psy.edges[b + 1] - 1) * 0.5;
                for (int side = 0; side < 2; side++) {  // vänster och höger om bandets mitt
                    int from = side ? int(std::floor(centre)) + 1 : psy.edges[b], to = side ? psy.edges[b + 1] : int(std::floor(centre)) + 1;
                    int other = side ? b + 1 : b - 1;
                    double amp = fill[b], ratio = 1;
                    if (other >= 0 && other < nb && fill[other] > 0) {
                        double mid = (psy.edges[other] + psy.edges[other + 1] - 1) * 0.5, slope = (level[other] - level[b]) / (mid - centre);
                        amp = std::exp(level[b] + slope * (from - centre)); ratio = std::exp(slope);
                    }
                    for (int k = from; k < to; k++, amp *= ratio) {
                        if (X[k] != 0) continue;
                        // Exakt i mitten gäller bandets egen styrka.
                        double a_ = k == centre ? fill[b] : amp;
                        seed = seed * 1664525u + 1013904223u;
                        X[k] = seed & 0x80000000u ? a_ : -a_;
                    }
                }
            }
            before = now;
        }
    });
    const size_t PIECE = 256, pieces = (nf + PIECE - 1) / PIECE;
    for (size_t odd = 0; odd < 2; odd++)
        parallelFor(ch * ((pieces + 1 - odd) / 2), [&](size_t j) {
            size_t c = j % ch, piece = j / ch * 2 + odd;
            for (size_t f = piece * PIECE; f < std::min(nf, (piece + 1) * PIECE); f++)
                synthesise(&spectra[c][f * HOP], f, isShort[f], f && isShort[f - 1], f + 1 < nf && isShort[f + 1], lt, st, y[c]);
        });
    a.s.resize(a.frames * ch);
    for (size_t i = 0; i < a.frames; i++) {
        if (ch == 2) { a.s[i * 2] = clamp16(std::lrint(y[0][i] + y[1][i])); a.s[i * 2 + 1] = clamp16(std::lrint(y[0][i] - y[1][i])); }
        else for (int c = 0; c < ch; c++) a.s[i * ch + c] = clamp16(std::lrint(y[c][i]));
    }
    return a;
}

}  // namespace

Bytes encodeLossy(const Audio& a, double kbps) { return encodeLow(a, kbps); }
Audio decodeLossy(const Bytes& stream) {
    if (stream.size() < 23 || stream[5] != 16) fail("unsupported lossy stream version");
    return decodeLow(stream);
}
}  // namespace lum8
