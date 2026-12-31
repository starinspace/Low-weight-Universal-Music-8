# LUM8

### Low-weight-Universal-Music-8

**Alias:** NEON · **Project release:** 6.0

LUM8 is an audio codec written in C++17 with four lossy presets and a lossless mode. The encoder, the decoder and the library need only the C++ standard library. `ffmpeg` is optional and used by the command line tool for FLAC and other input formats.

> **Format change:** release 6.0 uses new stream formats. Files made with release 5.x (Python or C++) cannot be read. Encode them again from the source audio.

## Presets

| Preset | Average bitrate | Use |
|---|---|---|
| `lossless` | varies | Bit-exact for 16-bit PCM |
| `high` (default) | 256 kbit/s | Best lossy quality |
| `medium` | 192 kbit/s | Everyday listening |
| `low` | 128 kbit/s | Small files |
| `nano` | 64 kbit/s | Smallest files, audible losses |

Best quality: lossless. Next best: high (suits most music). Medium is fine with minor quality loss. Low and nano are best for speech, though they also handle string-based classical and ambience very well.

`--kbps` overrides the average bitrate of a lossy preset. Lossy presets resample sources above 48 kHz to 44.1 kHz unless `--rate 0` is given. LUM8 stores **16-bit** audio: a 24-bit source is reduced to 16 bits, also in `lossless`.

## Build

Linux:

```bash
sudo apt install g++ make ffmpeg
make                 # or: make NATIVE=1
```

CMake (Linux, macOS):

```bash
cmake -S . -B build && cmake --build build
```

Windows: run `build_windows.bat` (CMake and Visual Studio Build Tools). The Windows command line tool reads 16-bit WAV only. The Windows and macOS builds have not been tested.

## Use

```bash
./lum8 encode song.flac song.lum8                    # high
./lum8 encode song.flac song.lum8 --preset low
./lum8 encode song.flac song.lum8 --preset lossless
./lum8 decode song.lum8 restored.flac                # or .wav
./lum8 info song.lum8
./lum8 cover song.lum8 cover.jpg
```

## Metadata

All tags and pictures from FLAC sources are stored in the `.lum8` file and restored when decoding to FLAC. See [docs/METADATA.md](docs/METADATA.md) for the tag list and how to read them.

## How it works

**Lossy presets** (`nano`, `low`, `medium`, `high`) share one codec and differ only in bitrate:

1. Stereo is turned into mid and side.
2. An MDCT splits the sound into 1024 frequencies per block. Attacks switch to eight short blocks to limit pre-echo.
3. A psychoacoustic model (threshold in quiet, masking between bands, tonal or noisy character) sets the quantiser step of each band.
4. The encoder weighs the error of each value against its cost in bits.
5. Context-adaptive rANS packs the values.
6. Values that round to zero are filled with noise at the band's level, so high frequencies are kept.

The bitrate is variable: one quality level is used for the whole track, chosen to reach the requested average.

**Lossless:** linear prediction of order up to 32, per-block stereo decorrelation and Rice coding.

Details: [docs/FORMAT.md](docs/FORMAT.md). To use LUM8 in your own program: [docs/IMPLEMENTING.md](docs/IMPLEMENTING.md).

## Measurements

Totals for three tracks on one desktop PC, times including process start:

| Format | Size (MB) | Encode (s) | Decode (s) | SNR (dB) | Spectral distance | Audible noise |
|---|---|---|---|---|---|---|
| LUM8 lossless | 72.0 | 1.7 | 1.0 | exact | 0 | 0 |
| LUM8 high | 23.7 | 5.3 | 1.9 | 36.2 | 2.64 | 0.75 |
| LUM8 medium | 17.9 | 5.3 | 1.8 | 32.0 | 3.27 | 1.35 |
| LUM8 low | 12.1 | 4.9 | 1.8 | 26.6 | 4.17 | 2.60 |
| LUM8 nano | 6.2 | 4.6 | 1.7 | 18.9 | 5.41 | 5.66 |
|---|---|---|---|---|---|---|
| Ogg Vorbis 128 | 11.6 | 6.3 | 0.6 | 22.5 | 7.47 | 2.85 |
| MP3 320 | 29.4 | 7.4 | 0.7 | 38.0 | 3.75 | 0.30 |
| FLAC | 73.5 | 0.9 | 0.3 | exact | 0 | 0 |

LUM8 sizes include cover art; the other files do not. Spectral distance and audible noise are lower-is-better. The audible noise figure comes from a simplified model written for this project, so it is **not** an independent measure. None of these numbers replaces a blind listening test.

## Spectrograms

<img width="494" height="228" alt="original" src="https://github.com/user-attachments/assets/7a701c9d-6ef6-4978-9b2f-1235e1a04885" />
<img width="494" height="228" alt="lossless" src="https://github.com/user-attachments/assets/f82a249b-c53f-4c6f-afe2-f417858477d8" />
<img width="494" height="228" alt="high" src="https://github.com/user-attachments/assets/62549e15-ffda-452b-972c-915a00c07b97" />
<img width="494" height="228" alt="medium" src="https://github.com/user-attachments/assets/d4da7a41-b349-4d33-a625-b0dd321bd8a9" />
<img width="494" height="228" alt="low" src="https://github.com/user-attachments/assets/cc81b73b-00f9-4bbe-aa9c-261f8bcc9078" />
<img width="494" height="228" alt="nano" src="https://github.com/user-attachments/assets/9d724575-a984-4995-b972-38a4518a296b" />

COMPARED TO

<img width="494" height="228" alt="flac" src="https://github.com/user-attachments/assets/1b57d36b-844c-4bab-909e-f66dcde1280c" />
<img width="494" height="228" alt="mp3_256" src="https://github.com/user-attachments/assets/5a69178d-4f50-4438-9a59-d7ce387ade10" />
<img width="494" height="228" alt="mp3_192" src="https://github.com/user-attachments/assets/20c5ca01-261c-4612-b0cd-a134c22b2382" />
<img width="494" height="228" alt="mp3_64" src="https://github.com/user-attachments/assets/f80bd545-ed61-4198-9b47-7dc9cbf375b3" />
<img width="494" height="228" alt="mp3_128" src="https://github.com/user-attachments/assets/cf9cea2e-7cea-40b5-bd15-6a78825b12b4" />


## Limitations

- 16-bit output; no 24-bit or floating-point storage.
- Lossy decoding is slower than MP3 or Vorbis (still far faster than real time on a desktop PC).
- The whole file is decoded into memory when opened.
- No player plug-ins yet; a player needs to integrate the library.
- No quality advantage over established codecs has been shown by listening tests.

## License

MIT License. See [LICENSE](LICENSE).
