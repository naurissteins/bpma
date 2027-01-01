# BPMA

A small, fast command-line tool that estimates the tempo (BPM) of an audio file.

```sh
$ bpma song.wav
128.0
```

## Install

On Arch Linux:

```sh
sudo pacman -S --needed clang meson ninja pkgconf libsndfile kissfft
meson setup build --buildtype=release
meson compile -C build
sudo meson install -C build
```

Other systems need a C11 compiler, Meson 1.0+, Ninja, pkg-config, libsndfile 1.2+, and
KissFFT 131.1.0+ (float).

## Usage

```sh
bpma song.wav
bpma --min-bpm 150 --max-bpm 190 song.wav
```

| Option | Description |
|---|---|
| `--min-bpm BPM` | Lowest BPM to report (default 60) |
| `--max-bpm BPM` | Highest BPM to report (default 240) |
| `-h`, `--help` | Show help |
| `-V`, `--version` | Show version |
| `--` | Treat the next argument as a file name |

WAV, FLAC, MP3, Ogg Vorbis, Opus and AIFF are tested, and need a libsndfile built with
support for them. AAC/M4A is not supported. Files can be up to six hours long, at 8 to
192 kHz.

A five-minute track takes about half a second and 14 MB of memory on a Ryzen 7 5700X.

## Accuracy

BPMA is experimental. It can report half or double the real tempo, such as 87 instead of
174. If you know the rough tempo, set a range and BPMA halves or doubles its estimate to
fit.

In a test on 66 drum recordings, 61% of results were exact and 89% were exact or off by
half/double. Files without a clear tempo give an error instead of a guess.

## Exit status

| Code | Meaning |
|---|---|
| `0` | Success |
| `1` | Internal error |
| `2` | Invalid command line |
| `3` | File could not be read |
| `4` | No reliable tempo, or none fits the range |

Results go to standard output and errors to standard error.

## License

MIT. KissFFT is BSD-3-Clause; see `LICENSES/KissFFT.txt`.
