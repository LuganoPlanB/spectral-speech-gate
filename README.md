# Spectral Speech Gate

A standalone C++20 library that prepares speech audio for transcription. It
takes decoded mono float samples at the source rate and returns mono float
samples at 16 kHz. An empty buffer means the window was skipped.

The library replaces nonfinite samples, then uses a nonstationary spectral
gate based on the `noisereduce` 3.0.3 defaults to estimate and reduce background
noise. It runs WebRTC voice activity detection (VAD) on the original audio
first and the denoised audio second. It resamples kept windows to 16 kHz using
linear interpolation. Each result includes the VAD counters and denoising status.

Use one `Preprocessor` per file and pass windows in order, at most 30 seconds
each. The instance carries VAD and hangover state across windows. Construct it
with `false` to skip denoising and VAD while still replacing nonfinite samples
and resampling.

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

To use the library in another CMake project, call `add_subdirectory()` and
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

The caller handles container decoding, channel mixing, media timestamps,
inference, and transcript filtering.

## Reference fixtures

The fixtures contain little-endian float32 inputs and outputs. The reference
used Python 3.11 and the dependencies pinned in
[`tests/reference-requirements.txt`](tests/reference-requirements.txt).
The cases use synthetic speech and seeded noise to cover source rates from
8 to 48 kHz, partial frames, a 600,000-sample denoiser boundary, digital
silence, hangover, nonfinite input, gating overrides, and bypass.

The native test requires an exact match for output length, denoising status,
and VAD counters. For the waveform, it allows up to 1e-6 absolute error per
sample and 1e-7 root-mean-square error per window.

The [GitHub Actions workflow](.github/workflows/ci.yml) runs all 16 cases
on pushes, pull requests, and manual runs. On Linux, it tests a GCC Release
build and a Clang build with AddressSanitizer.

To regenerate fixtures, supply the path to a compatible Python preprocessing
module. The native tests run directly against the committed fixtures.

```sh
python3.11 -m venv .venv
.venv/bin/python -m pip install -r tests/reference-requirements.txt
.venv/bin/python tests/generate_fixtures.py /path/to/audio_processing.py
```

The bundled speech seed was generated with FFmpeg's Flite filter using the
`slt` voice reading “The next train arrives at seven.”

## Dependencies

- [WebRTC VAD](third_party/webrtcvad/LICENSE) comes from the
  `webrtcvad-wheels` 2.0.14 source distribution. SHA-256
  `5f59c8e291c6ef102d9f39532982fbf26a52ce2de6328382e2654b0960fea397`.
- [FFTW3](https://www.fftw.org/) provides the forward and inverse real transforms.
- The spectral gate follows the [noisereduce reference](https://github.com/timsainb/noisereduce/tree/v3.0.3/noisereduce/spectralgate).
  See its [MIT notice](third_party/noisereduce/LICENSE).

## Copyright and license

Copyright (C) 2026-2027 Plan-B.foundation

Designed and maintained by Denis Roio

`SPDX-License-Identifier: AGPL-3.0-only`

Spectral Speech Gate is free software. You can redistribute it and/or modify
it under the terms of the GNU Affero General Public License, version 3, as
published by the Free Software Foundation.

This software is distributed in the hope that it will be useful, but WITHOUT
ANY WARRANTY, without even the implied warranty of MERCHANTABILITY or FITNESS
FOR A PARTICULAR PURPOSE. See the [full license text](LICENSE) for details.
