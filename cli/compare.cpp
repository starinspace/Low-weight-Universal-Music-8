// Objective comparison of two WAV files: waveform SNR, spectral distance and a simple audibility estimate.
#include <cstdio>
#include "../src/common.h"

using namespace lum8;
namespace {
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

struct Metrics { double sig, err, qsig, qerr, dist; int maxe; double asig, aerr; };
static Metrics measure(const Audio& a, const Audio& b) {
    double sig = 0, err = 0; int maxe = 0;
    for (size_t i = 0; i < a.s.size(); i++) {
        int e = b.s[i] - a.s[i];
        sig += double(a.s[i]) * a.s[i]; err += double(e) * e; maxe = std::max(maxe, std::abs(e));
    }
    const size_t N = 4096;
    vector<std::pair<double, std::pair<double, double>>> frames;
    vector<C> w(N / 2), A(N), B(N);
    for (size_t k = 0; k < N / 2; k++) w[k] = std::polar(1.0, -2 * M_PI * k / N);
    double dist = 0; size_t count = 0, k2 = 0;
    double asig = 0, aerr = 0;
    vector<double> aw(N / 2 + 1);
    for (k2 = 0; k2 <= N / 2; k2++) {
        double f2 = std::pow(double(k2) * a.rate / N, 2);
        double r = 148693636.0 * f2 * f2 / ((f2 + 424.36) * std::sqrt((f2 + 11599.29) * (f2 + 544496.41)) * (f2 + 148693636.0));
        aw[k2] = r * r;
    }
    for (size_t s = 0; s + N <= a.frames; s += N) {
        double fs = 0, fe = 0;
        for (int c = 0; c < a.ch; c++) {
            for (size_t i = 0; i < N; i++) {
                double u = a.s[(s + i) * a.ch + c] / 32768.0, v = b.s[(s + i) * a.ch + c] / 32768.0;
                fs += u * u; fe += (u - v) * (u - v);
                double h = 0.5 - 0.5 * std::cos(2 * M_PI * i / (N - 1));
                A[i] = u * h; B[i] = v * h;
            }
            fft(A, w); fft(B, w);
            for (size_t k = 0; k <= N / 2; k++, count++) {
                dist += std::fabs(20 * std::log10(std::abs(A[k]) + 1e-3) - 20 * std::log10(std::abs(B[k]) + 1e-3));
                asig += aw[k] * std::norm(A[k]); aerr += aw[k] * std::norm(A[k] - B[k]);
            }
        }
        if (fs / (N * a.ch) > 1e-8) frames.push_back({fs, {fs, fe}});
    }
    std::sort(frames.begin(), frames.end());
    double qs = 0, qe = 0;
    for (size_t i = 0; i < std::max<size_t>(1, frames.size() / 10) && i < frames.size(); i++) { qs += frames[i].second.first; qe += frames[i].second.second; }
    return {sig, err, qs, qe, count ? dist / count : 0.0, maxe, asig, aerr};
}

// Hur mycket av felet som hörs: brus över maskeringströskeln, i hörselns frekvensband (dB, lägre är bättre).
static double audibleNoise(const Audio& a, const Audio& b) {
    const size_t N = 2048;
    vector<C> w(N / 2);
    for (size_t k = 0; k < N / 2; k++) w[k] = std::polar(1.0, -2 * M_PI * k / N);
    auto bark = [](double f) { return 13 * std::atan(0.00076 * f) + 3.5 * std::atan(std::pow(f / 7500, 2)); };
    vector<int> band(N / 2 + 1);
    int nb = 0;
    for (size_t k = 0; k <= N / 2; k++) { band[k] = int(bark(double(k) * a.rate / N) * 1.6); nb = std::max(nb, band[k] + 1); }
    vector<double> quiet(nb, 0);  // hörtröskeln i tystnad, om full skala spelas runt 96 dB
    for (size_t k = 1; k <= N / 2; k++) {
        double f = std::max(20.0, double(k) * a.rate / N) / 1000;
        double db = 3.64 * std::pow(f, -0.8) - 6.5 * std::exp(-0.6 * (f - 3.3) * (f - 3.3)) + 0.001 * f * f * f * f;
        quiet[band[k]] += std::pow(10, (std::min(db, 80.0) - 96) / 10) * N * N / 16 / (N / 2);
    }
    double sum = 0; size_t count = 0;
    vector<C> S(N), E(N);
    for (size_t s = 0; s + N <= a.frames; s += N) for (int c = 0; c < a.ch; c++) {
        for (size_t i = 0; i < N; i++) {
            double h = 0.5 - 0.5 * std::cos(2 * M_PI * i / N);
            double u = a.s[(s + i) * a.ch + c] / 32768.0, v = b.s[(s + i) * a.ch + c] / 32768.0;
            S[i] = u * h; E[i] = (v - u) * h;
        }
        fft(S, w); fft(E, w);
        vector<double> ps(nb, 0), pe(nb, 0), mask(nb);
        for (size_t k = 1; k <= N / 2; k++) { ps[band[k]] += std::norm(S[k]); pe[band[k]] += std::norm(E[k]); }
        mask = ps;
        for (int j = 1; j < nb; j++) mask[j] = std::max(mask[j], mask[j - 1] * 0.24);       // döljer uppåt, ca 10 dB per Bark
        for (int j = nb - 2; j >= 0; j--) mask[j] = std::max(mask[j], mask[j + 1] * 0.022);  // nedåt, ca 27 dB per Bark
        for (int j = 0; j < nb; j++) {
            if (quiet[j] <= 0) continue;
            double limit = mask[j] * 0.04 + quiet[j];  // brus 14 dB under ljudet i bandet döljs
            sum += 10 * std::log10(1 + pe[j] / limit); count++;
        }
    }
    return count ? sum / count : 0;
}

}  // namespace

// Prints: SNR quietSNR spectralDistance maxError aWeightedSNR audibleNoise
void compareFiles(const string& pa, const string& pb) {
    Audio a = parseWav(readFile(pa)), b = parseWav(readFile(pb));
    if (a.ch != b.ch || a.frames != b.frames || a.rate != b.rate) fail("the two files differ in shape");
    Metrics m = measure(a, b);
    auto db = [](double s, double e) { char t[32]; if (e == 0) return string("exact"); snprintf(t, sizeof t, "%.2f", 10 * std::log10(s / e + 1e-12)); return string(t); };
    printf("%s %s %.2f %d %s %.2f\n", db(m.sig, m.err).c_str(), db(m.qsig, m.qerr).c_str(), m.dist, m.maxe, db(m.asig, m.aerr).c_str(), audibleNoise(a, b));
}
