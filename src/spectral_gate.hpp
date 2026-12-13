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

#include <optional>
#include <span>
#include <vector>

namespace spectral_speech_gate::detail {

// Empty optional signals a numerical failure. The caller bypasses the gate.
std::optional<std::vector<float>> spectral_gate(std::span<const float> audio, int rate);

} // namespace spectral_speech_gate::detail
