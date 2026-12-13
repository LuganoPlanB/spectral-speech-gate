# Spectral Speech Gate

A standalone C++20 library for speech preprocessing. It accepts decoded mono
float samples at the source rate and returns mono float samples at 16 kHz, or an
empty buffer if the window should be skipped.

The pipeline sanitizes nonfinite samples, applies the default nonstationary
spectral gate from `noisereduce` 3.0.3, and runs WebRTC VAD over the original
and reduced audio in that order. It retains the detector and hangover state
between windows. The final linear resampler runs after that decision.
The result includes the VAD counters and denoising status.

Callers supply decoded audio and keep its media timestamps. Keep one
`Preprocessor` per file and feed windows in order, at most 30 seconds each.
Start a fresh instance when moving to the next file. Pass `false` to the
constructor for the Python switch that bypasses denoising and VAD while
keeping sample sanitation and resampling.

## Build and test

Build with a C and C++20 toolchain, CMake 3.20+, and the double-precision
FFTW3 development files. CMake can discover FFTW3 through its CMake package
or `pkg-config`. On Debian and Ubuntu, install them with
`sudo apt-get install libfftw3-dev pkg-config`.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

In another CMake project, add this directory with `add_subdirectory()` and
link `spectral_speech_gate::spectral_speech_gate`. Set `BUILD_TESTING=OFF`
for a library-only build.

```cpp
#include <spectral_speech_gate/preprocessor.hpp>

void process_decoded_audio(std::span<const float> mono, int rate,
                           spectral_speech_gate::Preprocessor& processor) {
    auto result = processor.process(mono, rate);
    // result.audio is the waveform to pass to the 16 kHz transcription stage.
    // An empty result.audio means this window was skipped.
}
```

The API starts at the decoded mono window boundary. Container decoding,
channel mixing, inference, and transcript filtering are handled by the
caller. WebRTC speech detection classifies speech activity. The spectral gate
estimates and attenuates background noise.

## Reference fixtures

`tests/fixtures` contains little-endian float32 inputs and outputs generated
by the Python reference using Python 3.11 and the versions in
`tests/reference-requirements.txt`. The cases use synthetic
speech and seeded noise and cover source rates from 8 to 48 kHz, partial
frames, a 600,000-sample denoiser boundary, digital silence, hangover,
nonfinite input, gating overrides, and bypass. The native test checks the
output length, gate status, and VAD counters exactly. Every output sample
is compared with a maximum absolute error of 1e-6 and per-window RMS error
of 1e-7.

The [GitHub Actions workflow](.github/workflows/ci.yml) runs all 16 cases
on pushes, pull requests, and manual runs. Both Linux jobs use the committed
reference fixtures. One builds with GCC in Release mode and the other builds
with Clang and AddressSanitizer.

To regenerate fixtures, supply the path to a compatible Python preprocessing
module. The native tests run directly against the committed fixtures.

```sh
python3.11 -m venv .venv
.venv/bin/python -m pip install -r tests/reference-requirements.txt
.venv/bin/python tests/generate_fixtures.py /path/to/audio_processing.py
```

The bundled speech seed was generated with FFmpeg's Flite filter using the
`slt` voice reading “The next train arrives at seven.”

## License and dependencies

Library and test sources use AGPL-3.0-only. See [LICENSE](LICENSE).

- [WebRTC VAD](third_party/webrtcvad/LICENSE) comes from the
  `webrtcvad-wheels` 2.0.14 source distribution. SHA-256
  `5f59c8e291c6ef102d9f39532982fbf26a52ce2de6328382e2654b0960fea397`.
- [FFTW3](https://www.fftw.org/) provides the forward and inverse real transforms.
- The spectral gate follows the [noisereduce reference](https://github.com/timsainb/noisereduce/tree/v3.0.3/noisereduce/spectralgate).
  See its [MIT notice](third_party/noisereduce/LICENSE).
