// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <optional>
#include <span>
#include <vector>

namespace spectral_speech_gate::detail {

// Empty optional signals a numerical failure. The caller bypasses the gate.
std::optional<std::vector<float>> spectral_gate(std::span<const float> audio, int rate);

} // namespace spectral_speech_gate::detail
