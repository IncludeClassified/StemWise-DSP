#include <native_engine/dsp/SampleRateConverter.h>
#include <native_engine/dsp/TimePitchProcessor.h>
#include <cmath>
#include <iostream>
#include <numbers>
#include <vector>

using namespace stemwise::audio::engine;

int main() {
    constexpr unsigned rate = 48000;
    constexpr std::size_t quantum = 256;
    TimePitchProcessor dsp(rate, quantum);
    if (!dsp.setControls(0.875F, 2.F)) return 1;
    const auto demand = dsp.primeRequirements();
    std::vector<float> input(2 * (demand.lookaheadInputFrames + rate * 2));
    // A synthetic diagnostic sinusoid; no recording, music or other asset.
    for (std::size_t i = 0; i < input.size() / 2; ++i) {
        const float x = 0.2F * std::sin(2.0 * std::numbers::pi * 220.0 * i / rate);
        input[2 * i] = input[2 * i + 1] = x;
    }
    const auto prime = dsp.prime(input.data(), demand.lookaheadInputFrames);
    if (prime.status != TimePitchPrimeStatus::Ok) return 2;
    std::size_t source = prime.nextInputOffsetFrames;
    std::vector<float> output(2 * quantum);
    SampleRateConverter converter(rate, 44100, quantum);
    std::vector<float> converted(2 * converter.diagnostics().maximumOutputFrames);
    std::size_t outFrames = 0;
    double energy = 0.0;
    for (unsigned i = 0; i < 128; ++i) {
        const auto needed = dsp.requiredInputFrames(quantum);
        const auto rendered = dsp.process(input.data() + source * 2, needed,
            output.data(), quantum, quantum);
        if (rendered.status != TimePitchProcessStatus::Ok) return 3;
        source += rendered.inputFramesConsumed;
        const auto resampled = converter.process(output.data(), rendered.outputFramesProduced,
            converted.data(), converted.size() / 2);
        if (resampled.status != SampleRateProcessStatus::Ok ||
            resampled.inputFramesConsumed != rendered.outputFramesProduced) return 4;
        outFrames += resampled.outputFramesProduced;
        for (std::size_t s = 0; s < resampled.outputFramesProduced * 2; ++s) {
            if (!std::isfinite(converted[s])) return 5;
            energy += converted[s] * converted[s];
        }
    }
    if (outFrames == 0 || energy <= 0.0) return 6;
    std::cout << "Synthetic DSP: " << source << " source frames (including priming), "
        << outFrames << " resampled frames, RMS " << std::sqrt(energy / (outFrames * 2)) << '\n';
}
