# RefMatch

A reference-mastering plug-in (AU / VST3 / standalone) for comparing your mix to a
commercial track:

- **Match EQ.** Learns the long-term spectrum of your mix and a reference, then
  builds a smooth EQ that moves your mix toward the reference. You control the
  amount, smoothing, max boost/cut, frequency range, and minimum or linear phase.
- **Loudness.** Integrated, short-term and momentary LUFS, loudness range and true
  peak for your mix and the reference (ITU-R BS.1770-4 / EBU R128, verified against
  the EBU Tech 3341/3342 test signals).
- **Level match.** A/B against the reference at the same loudness, so you compare
  tone, not volume.
- **Spotify preview.** Shows exactly how much Spotify will turn your track up or down
  (Quiet −19, Normal −14, Loud −11 LUFS, positive gain capped at −1 dBTP, Loud-mode
  limiter). You can also listen to your mix and the reference at that level.

## Getting a reference

1. **Load a file (recommended).** Buy the song in lossless form (Bandcamp, Qobuz,
   iTunes) and load it with **Load Reference…**. WAV, AIFF, FLAC, MP3 and Ogg are
   supported, plus M4A/AAC on macOS. The file is decoded into memory for A/B
   listening and is never modified.
2. **Capture from the sidechain.** Route any source to the plug-in's sidechain input
   and press **Capture Sidechain**. Only the measurements (spectrum and loudness)
   are kept, never the audio. Streaming apps play lossy, loudness-adjusted audio,
   so a purchased file gives a more accurate target.

**Save Profile** stores a reference's measurements (no audio) as a `.refmatch` file
for reuse in other sessions.

## Workflow

1. Insert RefMatch **last on your master bus**.
2. Load a reference.
3. Press **Learn Mix** and play your song, ideally the whole thing or the section
   that matches the reference. The match EQ (green) updates while it listens.
   Press it again to stop.
4. Start with **Amount** around 30–60 %. A full match rarely sounds best, because
   arrangements differ.
5. Use **MIX / REF** to A/B. With *Level-match reference* on, the reference is
   turned down (or up) to your mix's loudness.
6. Pick a **Spotify Preview** setting to hear both at Spotify's playback level.
   **Turn it off before you bounce.** It's for monitoring only.

After changing the EQ or your master chain, press **Reset** in the Loudness panel
and play the song again so the integrated loudness reflects the new version.

## Building

Requires CMake ≥ 3.22 and a C++17 compiler. JUCE 8.0.4 is downloaded automatically,
or you can point `-DJUCE_DIR=/path/to/JUCE` at a local copy.

### macOS (AU + VST3, universal binary)

You need Xcode (or the Command Line Tools) and CMake (`brew install cmake`).

```bash
cmake -S . -B build -G Xcode
```

```bash
cmake --build build --config Release
```

Install the built plug-ins:

```bash
cp -R build/RefMatch_artefacts/Release/AU/RefMatch.component ~/Library/Audio/Plug-Ins/Components/
```

```bash
cp -R build/RefMatch_artefacts/Release/VST3/RefMatch.vst3 ~/Library/Audio/Plug-Ins/VST3/
```

Check the AU loads correctly:

```bash
auval -v aufx Rfm1 Rfmt
```

### Windows (VST3)

```bash
cmake -S . -B build
```

```bash
cmake --build build --config Release
```

Copy `build/RefMatch_artefacts/Release/VST3/RefMatch.vst3` to
`C:\Program Files\Common Files\VST3`.

### Building in the cloud (no local toolchain)

Push this repo to GitHub. The workflow in `.github/workflows/build.yml` builds,
tests and `auval`-validates the macOS AU/VST3/standalone and the Windows VST3, then
uploads them as downloadable artifacts. Downloaded builds aren't notarized, so on
macOS clear the quarantine flag before use:

```bash
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/Components/RefMatch.component ~/Library/Audio/Plug-Ins/VST3/RefMatch.vst3
```

## Pro Tools

Pro Tools only loads AAX plug-ins, so load the AU or VST3 through your wrapper
(e.g. Blue Cat PatchWork, DDMF Metaplugin):

- Put the wrapper on the master fader / mix bus as the last insert.
- The plug-in reports its latency (≈5 ms for minimum phase, ≈90 ms for linear
  phase at 48 kHz). Delay compensation works when the wrapper passes it through to
  Pro Tools. Switch phase mode while stopped.
- Sidechain capture works only if your wrapper exposes a sidechain input. If it
  doesn't, use the file reference.
- A/B playback of a reference file follows the transport: it plays while Pro Tools
  is playing. **Restart** jumps back to the start of the reference.

## Tests

```bash
cmake -S . -B build -DREFMATCH_BUILD_PLUGIN_TESTS=ON
```

```bash
cmake --build build
```

```bash
./build/refmatch_tests
```

```bash
./build/RefMatchPluginTests_artefacts/Release/RefMatchPluginTests
```

- `refmatch_tests` checks the analysis core: EBU 3341/3342 loudness conformance at
  44.1/48/96 kHz, true peak, FIR accuracy, match-curve recovery, the Spotify gain
  model and the limiter.
- `RefMatchPluginTests` drives the real processor like a host would: reference
  loading, learning, the match moving the mix toward the reference, latency
  reporting, level match, the Spotify preview landing at −14 LUFS, the Loud-mode
  ceiling, A/B, state recall, profiles, random block sizes and mono. It also renders
  the editor to `editor.png`.

## Layout

```
core/      dependency-free DSP: loudness meter, spectrum analyser, match EQ, Spotify model
plugin/    JUCE processor, editor, spectrum view, reference file loading
tests/     core unit tests + plug-in integration test
```

## License

JUCE is dual-licensed (AGPLv3 or a commercial JUCE licence; the free Personal tier
covers small developers). Check its terms before distributing builds.
