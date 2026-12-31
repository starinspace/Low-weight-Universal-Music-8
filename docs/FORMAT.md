# LUM8 file format (release 6.0)

All multi-byte integers in headers are little-endian. The source in `src/` is the reference.

## Container (version 8)

| Offset | Size | Field |
|---|---|---|
| 0 | 5 | `LUM8!` |
| 5 | 1 | 8 |
| 6 | 1 | flags, must be 0 |
| 7 | 4 | metadata length M |
| 11 | M | metadata: repeated `type (1), length (4), data`; types 4 and 6 are FLAC VORBIS_COMMENT and PICTURE blocks |
| 11+M | rest | one codec stream |

## Stream header

`LUM8!`, version (1), sample rate (4), frames (4), channels (1), block size (2): 17 bytes.

## Lossy stream (version 16, block size 1024)

After the header: quality level (int16), flag byte count (4), one bit per frame marking short blocks (least significant bit first), then one length (4) per segment stream, then the streams. There are `frames / 1024 + 2` MDCT frames, split into segments of 512 frames. Streams are ordered by channel (mid, side for stereo), then segment. Each segment starts with fresh models and can be decoded on its own.

**Entropy coding.** 32-bit rANS, lower bound 2^23, byte renormalisation, 16-bit probabilities. Each binary probability is the mean of two adaptive estimates with shifts 4 and 7. An integer is coded as zero flag, sign, up to 14 unary bits and, if needed, 16 raw bits.

**Per frame:** four tonality values (difference to the previous frame), one energy per band (difference to the previous frame, 3 dB units, offset 8), then 1024 coefficients. Coefficient contexts depend on frequency region, expected size (energy against step), the two previous values and the same position in the previous frame.

**Quantiser step** per band comes from the energies and tonality through the psychoacoustic model (`Psy::steps`, integer units of 1.5 dB) plus the quality level: `step = 2^((4*s + level) / 16)`.

**Reconstruction:** orthonormal inverse MDCT with sine windows. A short-block frame holds eight 128-coefficient transforms, interleaved by frequency. Long windows next to a short block use a short slope. Zero values are replaced by noise matching the band energy.

The model tables are computed at run time with floating-point functions. Encoder and decoder must round them identically; this has been checked only on x86-64 Linux with GCC.

## Lossless stream (version 10, block size 4096)

After the header: one length (4) per block, then the blocks. Each block is an MSB-first bitstream.

- Stereo: 2-bit mode: 0 left/right, 1 left/side, 2 side/right, 3 mid/side, with `side = left - right`, `mid = (left + right) >> 1`.
- Per channel: 1-bit constant flag (then an 18-bit value). Otherwise 6-bit predictor order; if above 0: 4-bit shift, 14-bit coefficients, and `order` warm-up samples of 18 bits.
- 1-bit residual mode: Rice parameter per 128 values (5 bits), or a parameter that follows the signal.
- Residuals are zigzag mapped. A run of 24 ones escapes to a 32-bit value.
