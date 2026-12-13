#!/usr/bin/env python3
# Copyright (C) 2026-2027 Plan-B.foundation
# Designed and maintained by Denis Roio
# SPDX-License-Identifier: AGPL-3.0-only
#
# This file is free software. You can redistribute it and/or modify it
# under the terms of the GNU Affero General Public License, version 3,
# as published by the Free Software Foundation.
#
# This file is distributed in the hope that it will be useful, but WITHOUT
# ANY WARRANTY, without even the implied warranty of MERCHANTABILITY or
# FITNESS FOR A PARTICULAR PURPOSE. See the GNU Affero General Public
# License for more details.
#
# See the LICENSE file for the full license text.

"""Generate fixtures by running the upstream Python implementation."""

import argparse
import importlib.metadata
import importlib.util
from pathlib import Path
import sys

import numpy as np


FIXTURES = Path(__file__).parent / "fixtures"


def load_reference(source):
    spec = importlib.util.spec_from_file_location("audio_reference", source)
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference_module", type=Path, help="Path to the Python preprocessing module")
    args = parser.parse_args()
    for requirement in (FIXTURES.parent / "reference-requirements.txt").read_text().splitlines():
        name, version = requirement.split("==")
        installed = importlib.metadata.version(name)
        if installed != version:
            parser.error(f"{name} must be {version}, found {installed}")

    reference = load_reference(args.reference_module)
    seed = np.fromfile(FIXTURES / "speech_seed.f32", dtype="<f4")
    rng = np.random.default_rng(1284)
    lines = []
    processor = None

    def noisy_speech(rate, level):
        speech = reference.resample_audio_linear(seed, 16000, rate)
        return speech + rng.normal(0.0, level, len(speech)).astype(np.float32)

    def quiet_noise(count):
        return rng.uniform(-0.00009, 0.00009, count).astype(np.float32)

    def case(name, audio, rate, *, reset=True, enabled=True, mode=1, repeats=1,
             min_frames=3, min_ratio=0.02, utterance=180, hangover=300):
        nonlocal processor
        if reset:
            processor = reference.create_audio_preprocessor(
                enabled, vad_mode=mode, min_speech_frames=min_frames,
                min_speech_ratio=min_ratio, min_utterance_ms=utterance, hangover_ms=hangover,
            )
        messages = []

        def logger(message, *_):
            messages.append(message)

        audio.astype("<f4").tofile(FIXTURES / f"{name}.input.f32")
        reduced = reference.preprocess_audio(
            np.tile(audio, repeats), rate, processor, False, 0.0, logger
        )
        output, _ = reference.ensure_sample_rate(reduced, rate, False, 0.0, logger)
        output.astype("<f4").tofile(FIXTURES / f"{name}.output.f32")
        status = "applied"
        if not enabled:
            status = "disabled"
        elif any("digital silence" in message for message in messages):
            status = "digital_silence"
        elif any("Noise reduction bypassed" in message for message in messages):
            status = "numeric_fallback"
        stats = (
            processor.last_speech_frames, processor.last_total_frames,
            processor.last_max_run, int(processor.last_was_hangover)
        ) if processor else (0, 0, 0, 0)
        lines.append(" ".join(map(str, (
            name, rate, int(reset), int(enabled), mode, repeats, min_frames,
            min_ratio, utterance, hangover, len(output), status, *stats
        ))))

    case("speech_16k", noisy_speech(16000, 0.012), 16000)
    case("short_quiet_a", quiet_noise(161), 16000, reset=False)
    case("short_quiet_b", quiet_noise(2401), 16000, reset=False)
    case("exhaust_hangover", quiet_noise(2401), 16000, reset=False)
    case("expired_hangover", quiet_noise(2401), 16000, reset=False)
    case("speech_24k_tie", noisy_speech(24000, 0.014), 24000)
    case("digital_silence", np.zeros(480, dtype=np.float32), 24000, reset=False)
    case("quiet_after_silence", quiet_noise(1000), 24000, reset=False)
    case("speech_44100", noisy_speech(44100, 0.019)[:34123], 44100, mode=2)
    case("speech_8k", noisy_speech(8000, 0.018)[:11021], 8000, mode=0)
    case("speech_32k_tight_gate", noisy_speech(32000, 0.011)[:20031], 32000,
         mode=3, min_ratio=0.99)
    case("long_48k", noisy_speech(48000, 0.014), 48000, repeats=6)
    mixed = np.array([np.nan, 0.4, np.inf, -np.inf, -0.5], dtype=np.float32)
    case("bypass_rounding", mixed, 32000, enabled=False)
    case("bypass_empty", np.empty(0, dtype=np.float32), 16000, enabled=False)
    case("bypass_upsample", mixed, 8000, enabled=False)
    case("empty", np.empty(0, dtype=np.float32), 16000)
    (FIXTURES / "manifest.txt").write_text("\n".join(lines) + "\n", encoding="ascii")


if __name__ == "__main__":
    main()
