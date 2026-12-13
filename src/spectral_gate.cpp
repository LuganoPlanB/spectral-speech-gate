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

// Native implementation of the nonstationary gate in noisereduce 3.0.3.
#include "spectral_gate.hpp"

#include <fftw3.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <memory>
#ifndef __wasi__
#include <mutex>
#endif
#include <numbers>
#include <stdexcept>
#include <type_traits>

namespace spectral_speech_gate::detail {
namespace {

constexpr std::size_t fft_size = 1024;
constexpr std::size_t hop = fft_size / 4;
constexpr std::size_t bins = fft_size / 2 + 1;
constexpr std::size_t padding = 30000;
constexpr std::size_t chunk_size = 600000;
using Spectrum = std::array<std::complex<double>, bins>;
using FftWindow = std::array<double, fft_size>;

// FFTW execution can run in parallel, but planning and destruction cannot.
#ifndef __wasi__
std::mutex fftw_planner_mutex;
#endif

struct DestroyPlan {
    void operator()(fftw_plan plan) const noexcept {
#ifndef __wasi__
        std::lock_guard lock(fftw_planner_mutex);
#endif
        fftw_destroy_plan(plan);
    }
};

class RealFft {
public:
    RealFft() {
#ifndef __wasi__
        std::lock_guard lock(fftw_planner_mutex);
#endif
        forward_.reset(fftw_plan_dft_r2c_1d(fft_size, samples.data(), bins_.data(), FFTW_ESTIMATE));
        inverse_.reset(fftw_plan_dft_c2r_1d(fft_size, bins_.data(), samples.data(), FFTW_ESTIMATE));
        if (!forward_ || !inverse_) {
            throw std::runtime_error("Could not create FFTW3 plans for the spectral gate");
        }
    }

    // Both plans refer to buffers owned by this object.
    RealFft(const RealFft&) = delete;
    RealFft& operator=(const RealFft&) = delete;

    void forward(Spectrum& spectrum) {
        fftw_execute(forward_.get());
        for (std::size_t bin = 0; bin < bins; ++bin) {
            // SciPy's STFT scales by the inverse of the Hann window sum.
            spectrum[bin] = std::complex{bins_[bin][0], bins_[bin][1]} * (2.0 / fft_size);
        }
    }

    void inverse(const Spectrum& spectrum, std::span<const double> mask) {
        for (std::size_t bin = 0; bin < bins; ++bin) {
            bins_[bin][0] = spectrum[bin].real() * mask[bin];
            bins_[bin][1] = spectrum[bin].imag() * mask[bin];
        }
        fftw_execute(inverse_.get());
    }

    alignas(64) FftWindow samples{};

private:
    using Plan = std::unique_ptr<std::remove_pointer_t<fftw_plan>, DestroyPlan>;
    alignas(64) std::array<fftw_complex, bins> bins_{};
    Plan forward_;
    Plan inverse_;
};

const FftWindow hann = [] {
    FftWindow window{};
    for (std::size_t i = 0; i < fft_size; ++i) {
        window[i] = 0.5 - 0.5 * std::cos(2 * std::numbers::pi * i / fft_size);
    }
    return window;
}();

std::vector<Spectrum> stft(std::span<const double> padded, RealFft& fft) {
    // scipy.signal.stft adds half an FFT window of zeros on either end.
    // With padded=False it takes only complete FFT frames.
    std::vector<Spectrum> spectra(padded.size() / hop + 1);
    for (std::size_t frame = 0; frame < spectra.size(); ++frame) {
        const auto first = static_cast<std::ptrdiff_t>(frame * hop) -
                           static_cast<std::ptrdiff_t>(fft_size / 2);
        for (std::size_t i = 0; i < fft_size; ++i) {
            const auto index = first + static_cast<std::ptrdiff_t>(i);
            fft.samples[i] = index >= 0 && static_cast<std::size_t>(index) < padded.size()
                                 ? padded[index] * hann[i] : 0.0;
        }
        fft.forward(spectra[frame]);
    }
    return spectra;
}

bool make_mask(std::span<const Spectrum> spectra, double coefficient, std::span<double> mask) {
    std::vector<double> magnitude(spectra.size());
    std::vector<double> lowpass(spectra.size());
    const double feedback = 1.0 - coefficient;

    for (std::size_t bin = 0; bin < bins; ++bin) {
        for (std::size_t frame = 0; frame < spectra.size(); ++frame) {
            magnitude[frame] = std::abs(spectra[frame][bin]);
        }
        // filtfilt with padtype=None, initialized at the steady state of
        // the first sample in each direction.
        double previous = magnitude.front();
        for (std::size_t frame = 0; frame < spectra.size(); ++frame) {
            previous = coefficient * magnitude[frame] + feedback * previous;
            lowpass[frame] = previous;
        }
        for (std::size_t frame = spectra.size(); frame-- > 0;) {
            previous = coefficient * lowpass[frame] + feedback * previous;
            if (previous == 0.0 || !std::isfinite(previous)) {
                return false;
            }
            const double excess = (magnitude[frame] - previous) / previous;
            mask[frame * bins + bin] = 1.0 / (1.0 + std::exp(-(excess - 2.0) * 10.0));
        }
    }
    return true;
}

// The reference mask convolution is a normalized product of two triangles.
// Convolving each axis separately uses the same kernel and zero edge padding.
void smooth_axis(std::span<const double> input, std::span<double> output,
                 std::size_t lines, std::size_t length, std::size_t line_stride,
                 std::size_t step, std::size_t radius) {
    const double normalization = static_cast<double>((radius + 1) * (radius + 1));
    for (std::size_t line = 0; line < lines; ++line) {
        const auto base = line * line_stride;
        for (std::size_t i = 0; i < length; ++i) {
            const auto start = i - std::min(i, radius);
            const auto end = std::min(length - 1, i + radius);
            double sum = 0.0;
            for (std::size_t j = start; j <= end; ++j) {
                const auto distance = std::max(i, j) - std::min(i, j);
                sum += input[base + j * step] * (radius + 1 - distance);
            }
            output[base + i * step] = sum / normalization;
        }
    }
}

bool reconstruct(std::span<const Spectrum> spectra, std::span<const double> mask,
                 std::span<float> output, RealFft& fft) {
    const auto length = (spectra.size() - 1) * hop + fft_size;
    std::vector<double> signal(length), normalization(length);
    for (std::size_t frame = 0; frame < spectra.size(); ++frame) {
        fft.inverse(spectra[frame], mask.subspan(frame * bins, bins));
        for (std::size_t i = 0; i < fft_size; ++i) {
            const auto at = frame * hop + i;
            // The unnormalized inverse needs the Hann sum divided by FFT size.
            signal[at] += (fft.samples[i] * 0.5) * hann[i];
            normalization[at] += hann[i] * hann[i];
        }
    }
    // Remove SciPy's STFT boundary extension and the denoiser's context padding.
    for (std::size_t i = 0; i < output.size(); ++i) {
        const auto at = padding + fft_size / 2 + i;
        output[i] = static_cast<float>(signal[at] / normalization[at]);
        if (!std::isfinite(output[i])) {
            return false;
        }
    }
    return true;
}

} // namespace

std::optional<std::vector<float>> spectral_gate(std::span<const float> audio, int rate) {
    const auto frequency_radius = static_cast<std::size_t>(500 / (rate / (fft_size / 2.0)));
    const auto time_radius = static_cast<std::size_t>(50 / ((hop / static_cast<double>(rate)) * 1000));
    if (frequency_radius == 0 || time_radius == 0) {
        throw std::invalid_argument("Source rate is incompatible with noise reduction mask smoothing");
    }
    const double smoothing_frames = 2.0 * rate / hop;
    const double squared = smoothing_frames * smoothing_frames;
    const double coefficient = (std::sqrt(1.0 + 4.0 * squared) - 1.0) / (2.0 * squared);

    std::vector<float> output(audio.size());
    RealFft fft;
    const auto core_size = std::min(chunk_size, audio.size());
    for (std::size_t start = 0; start < audio.size(); start += core_size) {
        // For multi-chunk inputs the final chunk is filled out to chunk_size
        // before filtering, even when only a short tail will be returned.
        std::vector<double> padded(core_size + 2 * padding);
        const auto prefix = std::min(start, padding);
        const auto begin = start - prefix;
        const auto end = std::min(audio.size(), start + core_size + padding);
        std::copy(audio.begin() + begin, audio.begin() + end, padded.begin() + padding - prefix);

        const auto spectra = stft(padded, fft);
        std::vector<double> mask(spectra.size() * bins);
        if (!make_mask(spectra, coefficient, mask)) {
            return std::nullopt;
        }
        if (frequency_radius != 1 || time_radius != 1) {
            std::vector<double> filtered(mask.size());
            smooth_axis(mask, filtered, spectra.size(), bins, bins, 1, frequency_radius);
            smooth_axis(filtered, mask, bins, spectra.size(), 1, bins, time_radius);
        }
        const auto size = std::min(core_size, audio.size() - start);
        if (!reconstruct(spectra, mask, std::span(output).subspan(start, size), fft)) {
            return std::nullopt;
        }
    }
    return output;
}

} // namespace spectral_speech_gate::detail
