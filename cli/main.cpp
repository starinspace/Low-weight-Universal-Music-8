// lum8 command line tool. FLAC and other input formats, and FLAC output, go through ffmpeg.
#include <cstdio>
#include <fstream>
#include <map>
#ifndef _WIN32
#include <sys/wait.h>
#include <unistd.h>
#endif
#include "../src/common.h"

using namespace lum8;
void compareFiles(const string& a, const string& b);

namespace {
bool endsWith(string s, const string& e) {
    for (auto& c : s) c = char(tolower((unsigned char)c));
    return s.size() >= e.size() && !s.compare(s.size() - e.size(), e.size(), e);
}

#ifndef _WIN32
static void ffmpeg(vector<string> args) {
    args.insert(args.begin(), {"ffmpeg", "-nostdin", "-v", "error", "-y"});
    vector<char*> argv;
    for (auto& s : args) argv.push_back(&s[0]);
    argv.push_back(nullptr);
    pid_t pid = fork();
    if (pid == 0) { execvp("ffmpeg", argv.data()); _exit(127); }
    int status = 0;
    if (pid < 0 || waitpid(pid, &status, 0) < 0 || status != 0) fail("ffmpeg failed (is it installed?)");
}
static string tempFile(const char* suffix) {
    string s = string("/tmp/lum8XXXXXX") + suffix;
    int fd = mkstemps(&s[0], strlen(suffix));
    if (fd < 0) fail("cannot create a temporary file");
    close(fd);
    return s;
}
// ffmpeg tolkar "-namn" och "protokoll:namn", så relativa sökvägar får ./ framför.
static string safe(const string& p) { return p.empty() || p[0] == '/' ? p : "./" + p; }

// rate: -1 = automatiskt (över 48 kHz blir 44,1 kHz), 0 = behåll originalet.
static void addWavTags(const string& path, const vector<Block>& meta) {
    static const std::map<string, string> ids = {{"TITLE", "INAM"}, {"ARTIST", "IART"}, {"ALBUM", "IPRD"},
        {"DATE", "ICRD"}, {"GENRE", "IGNR"}, {"TRACKNUMBER", "ITRK"}, {"COMMENT", "ICMT"}};
    Bytes list = {'I','N','F','O'};
    for (auto& t : tags(meta)) {
        auto it = ids.find(t.first);
        if (it == ids.end()) continue;
        list.insert(list.end(), it->second.begin(), it->second.end());
        put(list, t.second.size() + 1, 4);
        list.insert(list.end(), t.second.begin(), t.second.end());
        list.push_back(0);
        if ((t.second.size() + 1) & 1) list.push_back(0);
    }
    if (list.size() == 4) return;
    Bytes d = readFile(path);
    d.insert(d.end(), {'L','I','S','T'});
    put(d, list.size(), 4);
    d.insert(d.end(), list.begin(), list.end());
    uint32_t n = d.size() - 8;
    for (int i = 0; i < 4; i++) d[4 + i] = n >> (8 * i);
    writeFile(path, d);
}

// FLAC ut: originalets tagg- och bildblock kopieras in oförändrade.
static void writeFlac(const string& path, const Audio& a, const vector<Block>& meta) {
    string wav = tempFile(".wav"), flac = tempFile(".flac");
    try {
        writeFile(wav, makeWav(a));
        ffmpeg({"-i", wav, "-map_metadata", "-1", "-c:a", "flac", flac});
        Bytes d = readFile(flac);
        size_t start = 0;
        vector<Block> keep;
        for (auto& b : flacBlocks(d, &start)) if (b.type == 0 || b.type == 3 || (b.type == 4 && meta.empty())) keep.push_back(b);
        keep.insert(keep.end(), meta.begin(), meta.end());
        Bytes o = {'f','L','a','C'};
        for (size_t i = 0; i < keep.size(); i++) {
            size_t n = keep[i].data.size();
            o.push_back(keep[i].type | (i + 1 == keep.size() ? 128 : 0));
            o.push_back(n >> 16); o.push_back(n >> 8); o.push_back(n);
            o.insert(o.end(), keep[i].data.begin(), keep[i].data.end());
        }
        o.insert(o.end(), d.begin() + start, d.end());
        writeFile(path, o);
    } catch (...) { unlink(wav.c_str()); unlink(flac.c_str()); throw; }
    unlink(wav.c_str()); unlink(flac.c_str());
}

// rate: -1 automatic (above 48 kHz becomes 44.1 kHz for lossy presets), 0 keep, else Hz.
Audio loadInput(const string& path, int rate) {
    if (endsWith(path, ".wav") && rate <= 0) {  // plain 16-bit WAV needs no ffmpeg
        try { Audio a = parseWav(readFile(path)); if (rate == 0 || a.rate <= 48000) return a; }
        catch (const std::exception&) {}
    }
    string tmp = tempFile(".wav");
    try {
        ffmpeg({"-i", safe(path), "-map", "0:a:0", "-c:a", "pcm_s16le", tmp});
        Audio a = parseWav(readFile(tmp));
        int target = rate < 0 ? (a.rate > 48000 ? 44100 : 0) : rate;
        if (target > 0 && target != int(a.rate)) {
            ffmpeg({"-i", safe(path), "-map", "0:a:0", "-ar", std::to_string(target), "-c:a", "pcm_s16le", tmp});
            a = parseWav(readFile(tmp));
        }
        unlink(tmp.c_str());
        return a;
    } catch (...) { unlink(tmp.c_str()); throw; }
}
#else
Audio loadInput(const string& path, int) { return parseWav(readFile(path)); }  // Windows: 16-bit WAV input
#endif

const char* HELP =
    "lum8 encode input output.lum8 [--preset nano|low|medium|high|lossless] [--kbps N] [--rate Hz|0]\n"
    "lum8 decode input.lum8 output.wav|output.flac\n"
    "lum8 info input.lum8\n"
    "lum8 cover input.lum8 picture.jpg\n"
    "lum8 compare original.wav other.wav     (SNR quietSNR spectral maxError aSNR audible)\n"
    "Presets: nano 64, low 128, medium 192, high 256 kbit/s (average), lossless 16-bit.\n";
}  // namespace

int main(int argc, char** argv) {
    try {
        if (argc < 3) { fputs(HELP, stderr); return 2; }
        string cmd = argv[1], in = argv[2], out = argc > 3 ? argv[3] : "", preset = "high";
        double kbps = -1; int rate = -1;
        for (int i = 4; i < argc && cmd == "encode"; i++) {
            string s = argv[i];
            if (s == "--preset" && i + 1 < argc) preset = argv[++i];
            else if (s == "--kbps" && i + 1 < argc) kbps = std::max(8.0, std::stod(argv[++i]));
            else if (s == "--rate" && i + 1 < argc) rate = std::stoi(argv[++i]);
            else fail("unknown option: " + s);
        }
        if (cmd == "info") {
            Lum l = unwrap(readFile(in));
            const Bytes& d = l.inner;
            if (d.size() < 17) fail("damaged file");
            uint32_t r = le(&d[6], 4), n = le(&d[10], 4);
            if (!r) fail("damaged file");
            printf("%u Hz, %d channels, %.1f s, %s\n", r, d[14], double(n) / r, d[5] == 10 ? "lossless" : "lossy");
            for (auto& t : tags(l.meta)) printf("%s=%s\n", t.first.c_str(), t.second.c_str());
            string mime; Bytes img;
            for (auto& b : l.meta) if (picture(b, mime, img)) printf("Picture: %s, %zu bytes\n", mime.c_str(), img.size());
            return 0;
        }
        if (out.empty()) { fputs(HELP, stderr); return 2; }
        if (cmd == "compare") compareFiles(in, out);
        else if (cmd == "cover") {
            string mime; Bytes img;
            for (auto& b : unwrap(readFile(in)).meta) if (picture(b, mime, img)) { writeFile(out, img); return 0; }
            fail("the file has no picture");
        } else if (cmd == "encode") {
            Audio a = loadInput(in, preset == "lossless" && rate < 0 ? 0 : rate);
            vector<Block> meta;
            for (auto& b : flacBlocks(readFile(in), nullptr)) {
                if (b.type == 4 || b.type == 6) meta.push_back(b);
                if (b.type == 0 && b.data.size() > 13) {
                    int depth = ((b.data[12] & 1) << 4 | b.data[13] >> 4) + 1;
                    if (depth > 16) printf("Warning: the source has %d bits, LUM8 stores 16.\n", depth);
                }
            }
            writeFile(out, encodeFile(a, preset, kbps, meta));
        } else if (cmd == "decode") {
            Bytes file = readFile(in);
            Audio a = decodeFile(file);
#ifndef _WIN32
            vector<Block> meta = unwrap(file).meta;
            if (endsWith(out, ".flac")) writeFlac(out, a, meta);
            else { writeFile(out, makeWav(a)); addWavTags(out, meta); }
#else
            writeFile(out, makeWav(a));
#endif
        } else { fputs(HELP, stderr); return 2; }
    } catch (const std::exception& e) { fprintf(stderr, "Error: %s\n", e.what()); return 1; }
    return 0;
}
