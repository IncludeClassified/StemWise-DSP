#pragma once

#include <array>
#include <cmath>
#include <cstddef>

namespace stemwise::audio::engine {

// Fractional playback within a matched waveform. Prepare the filters once
// during setup. Never design a filter or allocate from the rendering loop.
class PitchInterpolation final {
public:
    static constexpr int kTaps = 32;
    static constexpr int kStart = 1 - kTaps / 2;
    using Kernel = std::array<float, kTaps>;

    static const PitchInterpolation &prepared() {
        static const PitchInterpolation table;
        return table;
    }

    static constexpr int kFade = 144;

    const Kernel &filter(double fraction, int blend, Kernel &mix) const noexcept {
        const auto index = static_cast<int>(fraction * kPhases + .5);
        if (blend == 0) return down[index];
        if (blend == kFade) return up[index];
        const float weight = static_cast<float>(blend) / kFade;
        for (int tap = 0; tap < kTaps; ++tap) {
            const float a = down[index][tap];
            mix[tap] = a + (up[index][tap] - a) * weight;
        }
        return mix;
    }

private:
    static constexpr int kPhases = 512;
    using Bank = std::array<Kernel, kPhases + 1>;
    Bank up{}, down{};

    static void prepare(Bank &bank, double cutoff) {
        constexpr double pi = 3.141592653589793;
        for (int phase = 0; phase <= kPhases; ++phase) {
            auto &filter = bank[phase];
            double sum = 0;
            for (int i = 0; i < kTaps; ++i) {
                const double x = kStart + i - static_cast<double>(phase) / kPhases;
                const double w = 2 * pi * x / kTaps;
                const double window = .42 + .5 * std::cos(w) + .08 * std::cos(2 * w);
                const double sinc = x == 0 ? cutoff : std::sin(pi * cutoff * x) / (pi * x);
                sum += window * sinc;
                filter[i] = static_cast<float>(window * sinc);
            }
            for (float &tap : filter) tap = static_cast<float>(tap / sum);
        }
    }

    PitchInterpolation() {
        // Three semitones up put the first alias at 0.84 of input Nyquist.
        prepare(up, .765);
        prepare(down, 1.);
    }
};

}  // namespace stemwise::audio::engine
