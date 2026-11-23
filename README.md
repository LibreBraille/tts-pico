# SVOX Pico for Bread OS

`tts-pico` is the SVOX Pico speech engine for Bread OS readers, packaged for
the Openbread feeds. It depends on `bread-speech-runtime` (>= 0.6-3) and
registers `pico` / SVOX Pico on every supported firmware. NLS eReader firmware
discovers changes immediately; Braille Reader firmware needs a reboot. Select the
language voice in Settings > Speech > Voice.

This repository holds the provider, a small adapter between the speech runtime
and Pico. The engine itself is
[jpwhiting/svox-pico](https://github.com/jpwhiting/svox-pico), pinned by commit
in the Openbread recipe (`packages/tts-pico/package.yaml`) and built unmodified. Its bundled
`oldbinfiles` provide six voices, one per locale: `en-US`, `en-GB`, `de-DE`,
`es-ES`, `fr-FR` and `it-IT`. Both text-analysis and signal-generation resources are
installed for every voice under `/opt/share/tts-pico/lang`.

## Provider protocol

`provider voices` prints ID/tab/display-name rows. `provider synthesize VOICE RATE`
reads at most 4096 bytes of valid UTF-8 and emits exact-length mono 16-bit 16000 Hz
PCM WAV on stdout. It never opens audio hardware, forks a child, detaches or
changes its process group. Default Unix signal handling allows the existing
audio worker to cancel it. PCM is bounded to ten minutes; the engine uses a
2.5 MB fixed memory arena. WAV output starts after synthesis completes.

Language accents are preserved. Embedded NUL and malformed UTF-8 are rejected;
control bytes and angle brackets become spaces, so input cannot inject Pico's
file-play, file-write or synthesis markup. Only the adapter adds a native
`speed` command. The existing 80..450 provider rate maps to native Pico speed as
round(rate*100/175); the speech menu independently displays its 1..100% scale.
Pico's nominal words-per-minute conversion is approximate. Tempo changes inside
the engine, retaining the 16000 Hz output sample rate.

`NLS_PICO_DATA` overrides the data directory. Otherwise `NLS_AUDIO_ROOT` prefixes
the normal installed path. Missing language files produce a diagnostic and no
substitute audio. Installation and removal invalidate this provider's voice cache.

## Build and test

On Linux or WSL with Debian GCC/G++ 14 and `arm-linux-gnueabihf-gcc/g++`:

```sh
sh build.sh /path/to/svox-pico        # writes dist/
PICO_DATA=/path/to/svox-pico/oldbinfiles python3 test_provider.py
```

The build produces a host executable for the tests and a static Cortex-A5/VFPv3-D16
hard-float ARM executable with no dynamic-library requirements. Set `QEMU_ARM`
(for example `qemu-arm`) to also compare host and ARM audio.

The tests synthesize actual audio in all six voices and check native speed,
accented input, markup isolation, input limits, missing data, cancellation and the
ELF properties.

## Licenses

The adapter and its WAV/rate helper are MIT (`LICENSE`). Pico is Apache 2.0; its
`COPYING` and `NOTICE` are installed with the package. The static GNU runtime
notices are in `licenses/`. The package also installs `relink.tar.gz`, the ARM
objects and a script to relink the provider against a modified GNU runtime.
