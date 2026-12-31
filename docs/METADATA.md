# Metadata and tags

## What is stored

`lum8 encode` copies metadata **from FLAC sources**:

- **All Vorbis comments**, unchanged, including custom fields, lyrics and ReplayGain values.
- **All embedded pictures** (front cover, back cover and so on).

Not stored: cue sheet, seek table, application blocks and padding. Tags in MP3, M4A, Ogg or WAV sources are **not** copied. `lum8_encode_wav` in the library stores no metadata.

## Common tags

LUM8 does not limit the tag names. These are the usual Vorbis comment names:

| Tag | Meaning | Written to WAV as |
|---|---|---|
| `TITLE` | Track title | `INAM` |
| `ARTIST` | Performer | `IART` |
| `ALBUM` | Album title | `IPRD` |
| `DATE` | Release date or year | `ICRD` |
| `GENRE` | Genre | `IGNR` |
| `TRACKNUMBER` | Track number | `ITRK` |
| `COMMENT` | Comment | `ICMT` |
| `ALBUMARTIST` | Album artist | not written |
| `TRACKTOTAL` | Number of tracks | not written |
| `DISCNUMBER`, `DISCTOTAL` | Disc numbering | not written |
| `COMPOSER` | Composer | not written |
| `COPYRIGHT` | Copyright notice | not written |
| `ISRC` | Recording code | not written |
| `LYRICS` | Lyrics | not written |
| `REPLAYGAIN_TRACK_GAIN`, `REPLAYGAIN_TRACK_PEAK` | Track loudness | not written |
| `REPLAYGAIN_ALBUM_GAIN`, `REPLAYGAIN_ALBUM_PEAK` | Album loudness | not written |

ReplayGain values are kept but **not applied** by the decoder.

## What you get back

| Output | Tags | Pictures |
|---|---|---|
| `lum8 decode song.lum8 out.flac` | all, unchanged | all |
| `lum8 decode song.lum8 out.wav` | the seven marked above | none |
| Windows command line tool | none | none |

## Reading metadata

```bash
lum8 info song.lum8              # format, all tags, picture types and sizes
lum8 cover song.lum8 cover.jpg   # the first picture (use .png if info says image/png)
```

```c
const char *title = lum8_tag(h, "TITLE");      /* name is case-insensitive; NULL if absent */
size_t size; const char *mime;
const uint8_t *cover = lum8_cover(h, &size, &mime);   /* first picture; NULL if none */
```

Values are UTF-8. If a tag occurs several times (for example two `ARTIST` fields), `lum8_tag` returns the first; `lum8 info` lists them all. Returned pointers are valid until `lum8_close`.

## Storage in the file

The metadata area of the container (see [FORMAT.md](FORMAT.md)) holds records of `type (1 byte), length (4 bytes, little-endian), data`. Type 4 is the body of a FLAC `VORBIS_COMMENT` block and type 6 the body of a FLAC `PICTURE` block, exactly as defined by the FLAC specification.
