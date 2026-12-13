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

#pragma once

#include <cstddef>
#include <memory>
#include <span>
#include <vector>

namespace spectral_speech_gate {

inline constexpr int target_sample_rate = 16000;

struct VadSettings {
    int mode = 1;
    int min_speech_frames = 3;
    double min_speech_ratio = 0.02;
    int min_utterance_ms = 180;
    int hangover_ms = 300;
};

struct SpeechStats {
    std::size_t speech_frames = 0;
    std::size_t total_frames = 0;
    std::size_t max_run = 0;
    bool used_hangover = false;
};

enum class NoiseReduction { disabled, digital_silence, applied, numeric_fallback };

struct WindowResult {
    // Mono samples at target_sample_rate. Empty when the window was skipped.
    std::vector<float> audio;
    SpeechStats speech;
    NoiseReduction noise_reduction;
};

// Use one instance per media file, passing windows in their original order.
// The caller owns decoding, window boundaries and the original media timeline.
class Preprocessor {
public:
    explicit Preprocessor(bool enabled = true, VadSettings settings = {});
    ~Preprocessor();

    Preprocessor(const Preprocessor&) = delete;
    Preprocessor& operator=(const Preprocessor&) = delete;

    // Process up to 30 seconds of decoded mono float samples at the source rate.
    WindowResult process(std::span<const float> mono, int sample_rate);

private:
    struct Vad;
    std::unique_ptr<Vad> vad_;
};

} // namespace spectral_speech_gate
