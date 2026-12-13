// Copyright (C) 2026-2027 Plan-B.foundation
// Designed and maintained by Denis Roio
// SPDX-License-Identifier: AGPL-3.0-only
//
// This file is free software. You can redistribute it and/or modify it
// under the terms of the GNU Affero General Public License, version 3,
// as published by the Free Software Foundation.
//
// This file is distributed in the hope that it will be useful, but WITHOUT
// ANY WARRANTY, without even the implied warranty of MERCHANTABILITY or
// FITNESS FOR A PARTICULAR PURPOSE. See the GNU Affero General Public
// License for more details.
//
// See the LICENSE file for the full license text.

#include "spectral_speech_gate/preprocessor.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

namespace fs = std::filesystem;
using namespace spectral_speech_gate;

std::vector<float> read_floats(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("Can't open " + path.string());
    }
    std::vector<float> values;
    std::array<unsigned char, 4> bytes{};
    while (input.read(reinterpret_cast<char*>(bytes.data()), bytes.size())) {
        const auto word = std::uint32_t(bytes[0]) | (std::uint32_t(bytes[1]) << 8) |
                          (std::uint32_t(bytes[2]) << 16) | (std::uint32_t(bytes[3]) << 24);
        values.push_back(std::bit_cast<float>(word));
    }
    if (input.bad() || input.gcount() != 0) {
        throw std::runtime_error("Incomplete fixture " + path.string());
    }
    return values;
}

std::string status(NoiseReduction noise) {
    switch (noise) {
        case NoiseReduction::disabled: return "disabled";
        case NoiseReduction::digital_silence: return "digital_silence";
        case NoiseReduction::applied: return "applied";
        case NoiseReduction::numeric_fallback: return "numeric_fallback";
    }
    throw std::logic_error("Unknown noise reduction status");
}

bool run_parity(const fs::path& fixtures) {
    std::ifstream manifest(fixtures / "manifest.txt");
    if (!manifest) {
        throw std::runtime_error("Missing fixture manifest");
    }
    std::unique_ptr<Preprocessor> preprocessor;
    std::string name, expected_status;
    bool reset, enabled;
    int rate, repeats;
    VadSettings settings;
    SpeechStats expected;
    std::size_t sample_count, cases = 0, failed = 0;
    while (manifest >> name) {
        if (!(manifest >> rate >> reset >> enabled >> settings.mode >> repeats >>
              settings.min_speech_frames >> settings.min_speech_ratio >>
              settings.min_utterance_ms >> settings.hangover_ms >>
              sample_count >> expected_status >> expected.speech_frames >>
              expected.total_frames >> expected.max_run >> expected.used_hangover) ||
            repeats <= 0) {
            throw std::runtime_error("Invalid manifest row for " + name);
        }
        ++cases;
        if (reset) {
            preprocessor = std::make_unique<Preprocessor>(enabled, settings);
        }
        if (!preprocessor) {
            throw std::runtime_error("Missing preprocessor for " + name);
        }
        const auto seed = read_floats(fixtures / (name + ".input.f32"));
        const auto output = read_floats(fixtures / (name + ".output.f32"));
        std::vector<float> input;
        for (int repeat = 0; repeat < repeats; ++repeat) {
            input.insert(input.end(), seed.begin(), seed.end());
        }
        const auto actual = preprocessor->process(input, rate);
        const auto& speech = actual.speech;
        if (actual.audio.size() != sample_count || output.size() != sample_count ||
            speech.speech_frames != expected.speech_frames || speech.total_frames != expected.total_frames ||
            speech.max_run != expected.max_run || speech.used_hangover != expected.used_hangover ||
            status(actual.noise_reduction) != expected_status) {
            std::cerr << name << " mismatch. Samples " << actual.audio.size() << '/' << sample_count
                      << " | VAD " << speech.speech_frames << ',' << speech.total_frames << ','
                      << speech.max_run << ',' << speech.used_hangover << " expected "
                      << expected.speech_frames << ',' << expected.total_frames << ','
                      << expected.max_run << ',' << expected.used_hangover << " | gate "
                      << status(actual.noise_reduction) << '/' << expected_status << '\n';
            ++failed;
            continue;
        }

        // Full-scale float samples. Check both isolated errors and overall drift.
        constexpr double max_tolerance = 1e-6;
        constexpr double rms_tolerance = 1e-7;
        double largest = 0.0, sum_squared = 0.0;
        for (std::size_t i = 0; i < output.size(); ++i) {
            const double error = std::abs(static_cast<double>(actual.audio[i]) - output[i]);
            if (!std::isfinite(error)) {
                throw std::runtime_error("Non-finite waveform error in " + name);
            }
            largest = std::max(largest, error);
            sum_squared += error * error;
        }
        const double rms = output.empty() ? 0.0 : std::sqrt(sum_squared / output.size());
        std::cout << name << " | samples " << sample_count << " | max " << largest
                  << " | RMS " << rms << '\n';
        failed += largest > max_tolerance || rms > rms_tolerance;
    }
    std::cout << cases << " Python fixture cases, " << failed << " failed\n";
    return cases > 0 && failed == 0;
}

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc != 2) {
            throw std::invalid_argument("Expected the fixture directory");
        }
        return run_parity(argv[1]) ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
