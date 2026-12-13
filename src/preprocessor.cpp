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

#include "spectral_gate.hpp"
#include "webrtc/common_audio/vad/include/webrtc_vad.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <stdexcept>

namespace spectral_speech_gate {
namespace {

constexpr int frame_ms = 30;
constexpr std::array supported_rates{8000, 16000, 32000, 48000};

std::size_t frames_for(int milliseconds) {
    return static_cast<std::size_t>((milliseconds - 1) / frame_ms + 1);
}

std::vector<float> resample(std::span<const float> audio, int from, int to) {
    if (from == to || audio.empty()) {
        return {audio.begin(), audio.end()};
    }

    // Python round() resolves a half-integer toward the even integer.
    const double length = (audio.size() / static_cast<double>(from)) * to;
    auto count = static_cast<std::size_t>(length);
    const double remainder = length - static_cast<double>(count);
    if (remainder > 0.5 || (remainder == 0.5 && count % 2 != 0)) {
        ++count;
    }
    std::vector<float> output(std::max(std::size_t{1}, count));
    const auto sample_time = [from](std::size_t i) { return static_cast<double>(i) / from; };
    for (std::size_t i = 0; i < output.size(); ++i) {
        const double time = static_cast<double>(i) / to;
        if (time >= sample_time(audio.size() - 1)) {
            output[i] = audio.back();
            continue;
        }
        auto left = static_cast<std::size_t>(time * from);
        // Pick the bracket using the same divided timestamps as np.interp.
        if (sample_time(left) > time) {
            --left;
        } else if (sample_time(left + 1) <= time) {
            ++left;
        }
        const double slope = (static_cast<double>(audio[left + 1]) - audio[left]) /
                             (sample_time(left + 1) - sample_time(left));
        output[i] = static_cast<float>(audio[left] + slope * (time - sample_time(left)));
    }
    return output;
}

void sanitize(std::span<float> audio) {
    for (float& sample : audio) {
        if (std::isnan(sample)) {
            sample = 0.0f;
        } else if (std::isinf(sample)) {
            sample = std::copysign(1.0f, sample);
        }
    }
}

} // namespace

struct Preprocessor::Vad {
    VadSettings settings;
    std::unique_ptr<VadInst, decltype(&WebRtcVad_Free)> instance{nullptr, WebRtcVad_Free};
    std::size_t hangover = 0;

    explicit Vad(VadSettings config) : settings(config) {
        if (config.mode < 0 || config.mode > 3 || config.min_speech_frames <= 0 ||
            !(config.min_speech_ratio > 0.0 && config.min_speech_ratio <= 1.0) ||
            config.min_utterance_ms <= 0 || config.hangover_ms < 0) {
            throw std::invalid_argument("Invalid voice activity detection settings");
        }
        VadInst* handle = nullptr;
        const int status = WebRtcVad_Create(&handle);
        instance.reset(handle);
        if (status != 0 || WebRtcVad_Init(instance.get()) != 0 ||
            WebRtcVad_set_mode(instance.get(), config.mode) != 0) {
            throw std::runtime_error("Could not initialize WebRTC VAD");
        }
    }

    SpeechStats scan(std::span<const float> audio, int rate) {
        const int vad_rate = *std::min_element(
            supported_rates.begin(), supported_rates.end(), [rate](int a, int b) {
                return std::abs(a - rate) < std::abs(b - rate);
            });
        std::vector<float> resampled;
        if (vad_rate != rate) {
            resampled = resample(audio, rate, vad_rate);
            audio = resampled;
        }
        const auto frame_size = static_cast<std::size_t>(vad_rate * frame_ms / 1000);
        std::array<std::int16_t, supported_rates.back() * frame_ms / 1000> pcm{};
        SpeechStats stats;
        std::size_t run = 0;
        for (std::size_t start = 0; start < audio.size(); start += frame_size) {
            const auto used = std::min(frame_size, audio.size() - start);
            for (std::size_t i = 0; i < used; ++i) {
                pcm[i] = static_cast<std::int16_t>(
                    std::clamp(audio[start + i], -1.0f, 1.0f) * 32767.0f);
            }
            std::fill(pcm.begin() + used, pcm.begin() + frame_size, 0);
            const int speech = WebRtcVad_Process(instance.get(), vad_rate, pcm.data(), frame_size);
            if (speech < 0) {
                throw std::runtime_error("WebRTC VAD rejected an audio frame");
            }
            ++stats.total_frames;
            if (speech != 0) {
                ++stats.speech_frames;
                stats.max_run = std::max(stats.max_run, ++run);
            } else {
                run = 0;
            }
        }
        return stats;
    }

    bool keep(std::span<const float> original, std::span<const float> reduced,
              int rate, SpeechStats& stats) {
        const auto before = scan(original, rate);
        const auto after = scan(reduced, rate);
        stats = {std::max(before.speech_frames, after.speech_frames),
                 std::max(before.total_frames, after.total_frames),
                 std::max(before.max_run, after.max_run), false};
        const double ratio = static_cast<double>(stats.speech_frames) / stats.total_frames;
        if (stats.max_run >= static_cast<std::size_t>(settings.min_speech_frames) &&
            stats.speech_frames >= frames_for(settings.min_utterance_ms) &&
            ratio >= settings.min_speech_ratio) {
            // The Python calculation preserves one frame even at 0 ms.
            hangover = frames_for(settings.hangover_ms);
            return true;
        }
        stats.used_hangover = hangover != 0;
        hangover -= std::min(hangover, stats.total_frames);
        return stats.used_hangover;
    }
};

Preprocessor::Preprocessor(bool enabled, VadSettings settings)
    : vad_(enabled ? std::make_unique<Vad>(settings) : nullptr) {}

Preprocessor::~Preprocessor() = default;

WindowResult Preprocessor::process(std::span<const float> mono, int sample_rate) {
    if (sample_rate <= 0 || mono.size() / 30.0 > sample_rate) {
        throw std::invalid_argument("Expected a positive sample rate and at most 30 seconds of audio");
    }
    std::vector<float> original(mono.begin(), mono.end());
    sanitize(original);
    if (!vad_) {
        return {resample(original, sample_rate, target_sample_rate), {}, NoiseReduction::disabled};
    }
    if (std::ranges::all_of(original, [](float sample) { return sample == 0.0f; })) {
        vad_->hangover = 0;
        return {{}, {}, NoiseReduction::digital_silence};
    }

    const auto denoised = detail::spectral_gate(original, sample_rate);
    const std::span<const float> reduced = denoised ? std::span<const float>(*denoised) : original;
    WindowResult result{{}, {}, denoised ? NoiseReduction::applied : NoiseReduction::numeric_fallback};
    if (vad_->keep(original, reduced, sample_rate, result.speech)) {
        result.audio = resample(reduced, sample_rate, target_sample_rate);
    }
    return result;
}

} // namespace spectral_speech_gate
