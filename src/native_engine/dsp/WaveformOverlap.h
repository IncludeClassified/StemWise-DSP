#pragma once

#include "PitchInterpolation.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

namespace stemwise::audio::engine {

// Waveform-similarity overlap-add for the 48 kHz player. The spectral path runs
// continuously. Both branches use its lookahead and consume the same input, so
// a key change, a large speed change or an attack never requires another prime.
class WaveformOverlap final {
public:
    void configure(unsigned sampleRate, std::size_t capacity, std::size_t inputDelay,
                   std::size_t outputDelay) {
        if (sampleRate != 48'000U) return;
        samples.resize(kHistory * capacity);
        interpolator = &PitchInterpolation::prepared();
        timeline.resize(outputDelay);
        lookahead = static_cast<int>(inputDelay);
    }

    void activate(std::size_t channel) noexcept {
        if (channel < recent.size()) recent[channel].fill(0.0F);
        if (!samples.empty()) std::fill_n(samples.data() + channel * kHistory, kHistory, 0.0F);
    }

    void prime(float *const *input, std::size_t frames, std::size_t channels,
               float tempo, float pitch, unsigned period) noexcept {
        if (samples.empty()) return;
        cursor = previous = written = nextAnalysis = hold = wait = 0;
        clock = 0;
        phase = 0.;
        voicedHops = 0;
        rate = desired = playbackRate(tempo, pitch, period);
        filterBlend = rate > 1.F ? PitchInterpolation::kFade : 0;
        recentCount = 0;
        overlap = kBlend;
        averageEnergy = averagePeak = averageEdge = 0.0F;
        window = analysisWindow(period);
        // A seek can reuse this ring. No filter tap before the new origin
        // may read the previous recording or the end of a previous loop.
        for (std::size_t c = 0; c < channels; ++c)
            std::fill_n(samples.data() + (c + 1) * kHistory - PitchInterpolation::kTaps,
                PitchInterpolation::kTaps, 0.F);
        for (std::size_t i = 0; i < frames; ++i) append(input, i, channels);
        for (std::size_t t = 0; t < timeline.size(); ++t) {
            const int position = static_cast<int>(static_cast<float>(t) * tempo);
            timeline[t] = {position, desired, window};
            protectAttack(position, channels);
        }
        amount = desired > 0 && hold == 0 ? kFade : 0;
    }

    void startInterval(float tempo, float pitch, unsigned period) noexcept {
        desired = playbackRate(tempo, pitch, period);
        window = analysisWindow(period);
    }

    void render(float *const *input, std::size_t inputFrames, float *const *output,
                std::size_t frames, std::size_t channels, float tempo, double fraction) noexcept {
        if (samples.empty()) return;
        std::size_t fed = 0;
        for (std::size_t i = 0; i < frames; ++i) {
            // One delayed target per output frame follows BufferedTempo even
            // when several live edits are still inside the synthesis window.
            const Target due = timeline[clock];
            const int ahead = wrap(written - lookahead);
            timeline[clock] = {ahead, desired, window};
            if (++clock == timeline.size()) clock = 0;
            protectAttack(ahead, channels);
            fraction += tempo;
            while (fraction >= 1.0 && fed < inputFrames) {
                append(input, fed++, channels);
                fraction -= 1.0;
            }
            if (due.step > 0) rate = due.step;
            // Prepare the anti-alias filter 3 ms before a pitch increase,
            // then restore the top octave gradually when the key returns.
            constexpr int fade = PitchInterpolation::kFade;
            const auto future = (clock + fade - 1) % timeline.size();
            const bool lowPass = rate > 1.F || timeline[future].step > 1.F;
            filterBlend = std::clamp(filterBlend + (lowPass ? 1 : -1), 0, fade);
            amount = std::clamp(amount + (due.step > 0 && hold == 0 ? 1 : -1), 0, kFade);
            if (!amount) {
                for (std::size_t c = 0; c < std::min<std::size_t>(2, channels); ++c)
                    recent[c][recentCount % kTail] = output[c][i];
                ++recentCount;
                cursor = wrap(due.position + 1);
                phase = 0.;
                overlap = kBlend;
                wait = 0;
                continue;
            }

            if (recentCount >= kTail) alignEntry(channels);
            recentCount = 0;
            const int error = distance(due.position, cursor);
            if (wait > 0) --wait;
            if (overlap == kBlend && !wait && std::abs(error) >= kStart) {
                const int offset = match(error, channels, due.window);
                if (offset) {
                    previous = cursor;
                    cursor = wrap(cursor + offset);
                    overlap = 0;
                } else {
                    wait = kRetry;
                }
            }
            const float weight = ramp(overlap, kBlend);
            const float blend = ramp(amount, kFade);
            PitchInterpolation::Kernel mixed;
            const auto *kernel = rate == 1.F && phase == 0. && filterBlend == 0 ?
                nullptr : &interpolator->filter(phase, filterBlend, mixed);
            for (std::size_t c = 0; c < channels; ++c) {
                float value = read(c, cursor, kernel);
                if (overlap < kBlend) {
                    value = read(c, previous, kernel) * (1.0F - weight) + value * weight;
                }
                output[c][i] = output[c][i] * (1.0F - blend) + value * blend;
            }
            // One fractional phase for both sides of the splice and every lane.
            // Returning to unshifted PCM must not drop a fractional sample
            // in one frame. Repay it over at most 5 ms on the shared clock.
            if (rate == 1.F) phase = std::max(0., phase - 1. / 240.);
            phase += rate;
            const int stride = static_cast<int>(phase);
            phase -= stride;
            if (overlap < kBlend) {
                previous = wrap(previous + stride);
                ++overlap;
            }
            cursor = wrap(cursor + stride);
        }
    }

private:
    // 45 ms of input delay + 60 ms at up to 2x + overlap and search margin.
    static constexpr int kHistory = 16'384;
    static constexpr int kBlend = 16 * 48;
    static constexpr int kFade = 12 * 48;
    static constexpr int kStart = 216; // 4.5 ms of accumulated displacement
    static constexpr int kLimit = 18 * 48;
    static constexpr int kRetry = 8 * 48;
    static constexpr int kAnalysis = 2 * 48;
    static constexpr int kTail = 192;
    std::array<std::array<float, kTail>, 2> recent{};
    std::size_t recentCount = 0;
    // Four voice periods, with the detector working at 8 kHz. Keep the
    // fallback geometry for mixed or unvoiced material. Sample the choice
    // at a hop and finish each overlap using its original interval.
    static int analysisWindow(unsigned period) noexcept {
        return period == 0U ? kBlend : std::clamp(int(period) * 6 * 4, 12 * 48, 24 * 48);
    }
    int window = kBlend, voicedHops = 0, filterBlend = 0;
    struct Target { int position; float step; int window; };
    std::vector<float> samples;
    std::vector<Target> timeline;
    std::size_t clock = 0;
    const PitchInterpolation *interpolator = nullptr;
    double phase = 0.;
    float rate = 1.F, desired = 0.F;
    int cursor = 0, previous = 0, written = 0, lookahead = 0;
    int amount = 0, overlap = kBlend, wait = 0, nextAnalysis = 0, hold = 0;
    float averageEnergy = 0.0F, averagePeak = 0.0F, averageEdge = 0.0F;

    static int wrap(int value) noexcept { return value & (kHistory - 1); }
    static int distance(int to, int from) noexcept { return wrap(to - from + kHistory / 2) - kHistory / 2; }
    float playbackRate(float tempo, float pitch, unsigned period) noexcept {
        // A shifted sustained vowel needs the spectral envelope correction.
        // Keep it through short gaps in voicing rather than fluttering between
        // timbres on every unreliable pitch estimate.
        if (period != 0U) voicedHops = 3;
        else if (voicedHops > 0) --voicedHops;
        if (pitch != 0.F && voicedHops > 0) return 0.F;
        if (std::abs(pitch) > 3.F || (pitch != 0.F && tempo == 1.F)) return 0.F;
        const float step = pitch == 0.F ? 1.F : std::exp2(pitch / 12.F);
        return tempo >= .75F * step && tempo <= 1.25F * step ? step : 0.F;
    }
    float read(std::size_t channel, int position, const PitchInterpolation::Kernel *kernel) const noexcept {
        if (!kernel) return sample(channel, position);
        float result = 0;
        for (int i = 0; i < PitchInterpolation::kTaps; ++i)
            result += sample(channel, position + PitchInterpolation::kStart + i) * (*kernel)[i];
        return result;
    }
    static float ramp(int index, int length) noexcept {
        const float t = static_cast<float>(index) / static_cast<float>(length);
        return t * t * (3.0F - 2.0F * t);
    }
    float sample(std::size_t channel, int position) const noexcept {
        return samples[channel * kHistory + wrap(position)];
    }
    void append(float *const *input, std::size_t frame, std::size_t channels) noexcept {
        for (std::size_t c = 0; c < channels; ++c) samples[c * kHistory + written] = input[c][frame];
        written = wrap(written + 1);
    }

    // Inspect every source interval, including ones between fast output steps.
    // Sharp isolated attacks must stay on the exact timeline. Start fading to
    // the spectral path before the attack can enter either overlap window.
    void protectAttack(int ahead, std::size_t channels) noexcept {
        if (hold > 0) --hold;
        if (distance(ahead, nextAnalysis) < 0) return;
        float energy = 0.0F, peak = 0.0F, edge = 0.0F;
        for (std::size_t c = 0; c < std::min<std::size_t>(2, channels); ++c) {
            float last = sample(c, nextAnalysis - 1);
            for (int i = 0; i < kAnalysis; ++i) {
                const float x = sample(c, nextAnalysis + i);
                energy += x * x;
                edge += (x - last) * (x - last);
                last = x;
                peak = std::max(peak, std::abs(x));
            }
        }
        // A short hit over a continuous bed can have low mean power yet
        // disappear entirely between the ends of a long forward splice.
        // A consonant or snare over a bass note may have almost no change
        // in overall energy. Its high-frequency attack still needs one hit.
        if (edge > 48.F * averageEdge + .024F ||
            energy > 24.0F * averageEnergy + 0.0001F ||
            (peak > 4.25F * averagePeak + 0.025F && energy > 4.5F * averageEnergy)) {
            hold = static_cast<int>(timeline.size()) + 35 * 48;
        }
        averageEdge += (edge - averageEdge) * .125F;
        averageEnergy += (energy - averageEnergy) * 0.125F;
        averagePeak += (peak - averagePeak) * 0.125F;
        nextAnalysis = wrap(nextAnalysis + kAnalysis);
    }

    // The spectral tail can be half a cycle away from the same sustained
    // note on the source clock. Line up the incoming waveform before fading.
    void alignEntry(std::size_t channels) noexcept {
        int best = 0;
        float bestScore = 0.0F;
        for (int offset = -kStart; offset <= kStart; ++offset) {
            float dot = 0.0F, energy = 0.0F;
            for (std::size_t c = 0; c < std::min<std::size_t>(2, channels); ++c) {
                for (int j = 0; j < kTail; j += 3) {
                    const float a = recent[c][(recentCount + j) % kTail];
                    const float b = sample(c, cursor + offset + static_cast<int>((j - kTail) * rate));
                    dot += a * b;
                    energy += a * a + b * b;
                }
            }
            const float score = 2 * dot / (energy + 1e-8F) - 0.08F * std::abs(offset) / kStart;
            if (score > bestScore) {
                bestScore = score;
                best = offset;
            }
        }
        cursor = wrap(cursor + best);
    }

    // Only the Original stereo pair votes. Apply the same splice and taper to
    // every bus so changing a fader or attaching a part cannot steer playback.
    int match(int error, std::size_t channels, int length) const noexcept {
        const int displacement = std::abs(error);
        const int sign = error > 0 ? 1 : -1;
        auto score = [&](int offset, int step) {
            float dot = 0.0F, energy = 0.0F;
            for (std::size_t c = 0; c < std::min<std::size_t>(2, channels); ++c) {
                for (int j = 0; j < length; j += step) {
                    const float a = sample(c, cursor + j);
                    const float b = sample(c, cursor + j + offset);
                    dot += a * b;
                    energy += a * a + b * b;
                }
            }
            // Prefer a little room before the next correction when matches tie.
            return (2 * dot + 1e-9F) / (energy + 1e-9F) - 0.08F * std::abs(offset - 1.4F * error) / kLimit;
        };
        int best = error;
        float quality = -2.0F;
        auto consider = [&](int offset, int step) {
            const float value = score(offset, step);
            if (value > quality) {
                best = offset;
                quality = value;
            }
        };
        const int end = displacement + std::min(displacement, kLimit);
        for (int i = displacement * 2 / 3; i <= end; i += 4) consider(sign * i, 6);
        const int coarse = best;
        quality = -2.0F;
        for (int i = coarse - 4; i <= coarse + 4; ++i) consider(i, 1);

        // Let poor matches pass while there is still room on the source clock.
        const float pressure = static_cast<float>(displacement) / kLimit;
        if (pressure < 1.0F && quality < 1.0F - 0.17F * pressure * pressure) return 0;
        return best;
    }
};

}  // namespace stemwise::audio::engine
