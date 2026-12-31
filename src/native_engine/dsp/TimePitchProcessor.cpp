#include "TimePitchProcessor.h"
#include "WaveformOverlap.h"

#include <cstring> // The pinned FFT templates require std::memcpy to be declared first.
#include <signalsmith-stretch/signalsmith-stretch.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <vector>

namespace stemwise::audio::engine {
namespace {

constexpr std::uint32_t kMinimumSampleRateHz = 8'000;
constexpr std::uint32_t kMaximumSampleRateHz = 384'000;
constexpr std::size_t kMaximumConfiguredOutputFrames = 1U << 20U;
constexpr long kDeterministicSignalsmithSeed = 0x5354454D;
std::uint32_t checkedSampleRate(std::uint32_t sampleRateHz) {
    if (sampleRateHz < kMinimumSampleRateHz || sampleRateHz > kMaximumSampleRateHz) {
        throw std::invalid_argument("TimePitchProcessor sample rate is unsupported");
    }
    return sampleRateHz;
}

std::size_t checkedMaximumOutputFrames(std::size_t maximumOutputFrames) {
    if (maximumOutputFrames == 0 ||
        maximumOutputFrames > kMaximumConfiguredOutputFrames) {
        throw std::invalid_argument("TimePitchProcessor output quantum is invalid");
    }
    return maximumOutputFrames;
}

std::size_t checkedMaximumInputFrames(std::size_t maximumOutputFrames) {
    return checkedMaximumOutputFrames(maximumOutputFrames) * 2U + 1U;
}

std::size_t checkedChannelCount(std::size_t channelCount) {
    if (channelCount == 0 || channelCount > TimePitchProcessor::kMaximumChannelCount) {
        throw std::invalid_argument("TimePitchProcessor channel count is invalid");
    }
    return channelCount;
}

void saturatingIncrement(std::uint64_t &counter) noexcept {
    if (counter != std::numeric_limits<std::uint64_t>::max()) ++counter;
}

void saturatingAdd(std::uint64_t &counter, std::size_t amount) noexcept {
    const auto maximum = std::numeric_limits<std::uint64_t>::max();
    const auto wideAmount = static_cast<std::uint64_t>(amount);
    counter = wideAmount > maximum - counter ? maximum : counter + wideAmount;
}

bool controlsAreNeutral(float tempo, float pitchSemitones) noexcept {
    return tempo == 1.0F && pitchSemitones == 0.0F;
}

// Applying formant compensation to every FFT can nearly silence an isolated high note.
// Look for a repeating, multi-harmonic signal on the reference stereo pair. Share one
// decision across every part so a mute or solo never changes the timbre analysis.
class VoicedEnvelope final {
public:
    void observe(const float *left, const float *right, std::size_t frames, unsigned rate) noexcept {
        const auto stride = (rate + 4'000U) / 8'000U;
        for (std::size_t i = 0U; i < frames; ++i) {
            sum += left[i] + right[i];
            if (++count != stride) continue;
            samples[written++] = sum;
            sum = 0.0F;
            count = 0U;
            if (written != samples.size()) continue;
            const float target = confidence(rate / stride);
            strength += (target - strength) * 0.5F;
            if (strength < 0.01F) strength = 0.0F;
            std::memmove(samples.data(), samples.data() + kHop, (samples.size() - kHop) * sizeof(float));
            written -= kHop;
        }
    }

    [[nodiscard]] unsigned voicedPeriod() const noexcept {
        return strength >= .85F ? period : 0U;
    }

    float strength{0.0F};
private:
    static constexpr std::size_t kHop = 128U;
    std::array<float, 320> samples{};
    std::size_t written{0U};
    float sum{0.0F};
    unsigned count{0U};
    unsigned period{0U};

    [[nodiscard]] float confidence(unsigned rate) noexcept {
        // For a single sinusoid the neighbouring sum is proportional to its centre
        // sample. Require independent harmonic content before looking for periodicity.
        double energy = 0.0, adjacent = 0.0, cross = 0.0;
        constexpr auto end = 160U;
        for (unsigned i = 1U; i < end; ++i) {
            const double x = samples[i], y = samples[i - 1U] + samples[i + 1U];
            energy += x * x;
            adjacent += y * y;
            cross += x * y;
        }
        if (energy < 1e-12 || cross * cross >= 0.98 * energy * adjacent) return 0.0F;
        double best = 0.0;
        for (unsigned lag = rate / 450U; lag <= rate / 80U; ++lag) {
            double product = 0.0, delayed = 0.0;
            for (unsigned i = 1U; i < end; ++i) {
                const double y = samples[i + lag];
                product += samples[i] * y;
                delayed += y * y;
            }
            if (product <= 0.0) continue;
            const double similarity = product / std::sqrt(energy * delayed);
            if (similarity > best) {
                period = lag;
                best = similarity;
            }
        }
        return static_cast<float>(std::clamp((best - 0.6) / 0.3, 0.0, 1.0));
    }
};

}  // namespace

class TimePitchProcessor::Impl final {
public:
    Impl(
        std::uint32_t configuredSampleRateHz,
        std::size_t configuredMaximumOutputFrames,
        std::size_t configuredChannelCount,
        std::size_t configuredStride)
        : sampleRateHz(checkedSampleRate(configuredSampleRateHz)),
          maximumOutputFrames(checkedMaximumOutputFrames(configuredMaximumOutputFrames)),
          maximumInputFrames(checkedMaximumInputFrames(configuredMaximumOutputFrames)),
          channelCount(checkedChannelCount(configuredChannelCount)),
          interleavedStride(configuredStride == 0U ? channelCount : checkedChannelCount(configuredStride)),
          channelCapacity(interleavedStride),
          stretch(kDeterministicSignalsmithSeed),
          inputChannels(channelCapacity, std::vector<float>(maximumInputFrames, 0.0F)),
          outputChannels(channelCapacity, std::vector<float>(maximumOutputFrames, 0.0F)),
          planarInput(channelCapacity, nullptr),
          planarOutput(channelCapacity, nullptr) {
        if (interleavedStride < channelCount) throw std::invalid_argument("TimePitchProcessor stride is invalid");
        // splitComputation distributes spectral work on the render worker; configuration and all
        // project-owned allocation remain complete before rendering.
        stretch.configure(
            static_cast<int>(channelCapacity),
            static_cast<int>(
                sampleRateHz * TimePitchProcessor::kAnalysisBlockMilliseconds / 1'000U),
            static_cast<int>(
                sampleRateHz * TimePitchProcessor::kAnalysisIntervalMilliseconds / 1'000U),
            true);
        static_cast<void>(stretch.setActiveChannels(static_cast<int>(channelCount)));
        stretch.reset();
        stretch.setFormantBase(400.0F / static_cast<float>(sampleRateHz));
        applyTransposeSemitones(0.0F);
        configuredAnalysisBlockFrames = static_cast<std::size_t>(stretch.blockSamples());
        configuredAnalysisIntervalFrames = static_cast<std::size_t>(stretch.intervalSamples());
        configuredInputLatencyFrames = static_cast<std::size_t>(stretch.inputLatency());
        configuredOutputLatencyFrames = static_cast<std::size_t>(stretch.outputLatency());
        waveform.configure(sampleRateHz, channelCapacity, configuredInputLatencyFrames,
            configuredOutputLatencyFrames);
        maximumPrimeInputFrames = static_cast<std::size_t>(
            stretch.outputSeekLength(TimePitchProcessor::kMaximumTempo));
        const std::size_t scratchFrames = std::max(maximumInputFrames, maximumPrimeInputFrames);
        for (std::size_t channel = 0; channel < channelCapacity; ++channel) {
            inputChannels[channel].resize(scratchFrames);
            planarInput[channel] = inputChannels[channel].data();
            planarOutput[channel] = outputChannels[channel].data();
        }
        // The pinned configure() allocates its FFT, channel and pre-roll storage. First-prime
        // allocation checks cover every supported width; synthetic spectral renders here only
        // delay live lane changes on the render worker and do not prepare the song's actual PCM.
    }

    void applyTransposeSemitones(float semitones) noexcept {
        stretch.setTransposeSemitones(
            semitones,
            TimePitchProcessor::kTransposeTonalityLimitHz / static_cast<float>(sampleRateHz));
        if (semitones == 0.0F) {
            stretch.setFormantFactor(1.0F);
        }
    }

    void applyEnvelope() noexcept {
        if (pitchSemitones == 0.0F) return;
        // Leave some motion in the envelope. Near a full octave there may be too few
        // harmonics under the original resonances for a stable correction.
        const float depth = voice.strength * 0.7F * std::clamp(
            (12.0F - std::abs(pitchSemitones)) / 5.0F, 0.0F, 1.0F);
        if (depth > 0.0F) stretch.setFormantSemitones(pitchSemitones * (1.0F - depth), true);
        else stretch.setFormantFactor(1.0F);
    }

    struct InputPlan final {
        std::size_t frames{0};
        double nextRemainder{0.0};
    };

    [[nodiscard]] InputPlan inputPlan(std::size_t outputFrames) const noexcept {
        if (outputFrames == 0) return {};
        const double exactInput = inputFrameRemainder +
            static_cast<double>(outputFrames) * static_cast<double>(tempo);
        const double wholeInput = std::floor(exactInput);
        if (wholeInput > static_cast<double>(maximumInputFrames)) {
            return {maximumInputFrames + 1U, 0.0};
        }
        return {
            static_cast<std::size_t>(wholeInput),
            exactInput - wholeInput,
        };
    }

    // A callback may end anywhere inside an analysis hop. Use the exact
    // consumed input at each boundary, never samples from a later callback
    // segment, to choose the envelope, waveform window and transposition.
    void renderIntervals(std::size_t frames) {
        std::array<float *, kMaximumChannelCount> input{}, output{};
        std::size_t consumed = 0, rendered = 0;
        double fraction = inputFrameRemainder;
        while (rendered < frames) {
            if (hopRemaining == 0) {
                applyEnvelope();
                waveform.startInterval(tempo, pitchSemitones, voice.voicedPeriod());
                hopRemaining = configuredAnalysisIntervalFrames;
            }
            const auto count = std::min(frames - rendered, hopRemaining);
            const auto plan = inputPlan(rendered + count);
            const auto incoming = plan.frames - consumed;
            for (std::size_t c = 0; c < channelCount; ++c) {
                input[c] = planarInput[c] + consumed;
                output[c] = planarOutput[c] + rendered;
            }
            stretch.process(input, static_cast<int>(incoming), output, static_cast<int>(count));
            waveform.render(input.data(), incoming, output.data(), count, channelCount, tempo, fraction);
            voice.observe(input[0], input[channelCount > 1U ? 1U : 0U], incoming, sampleRateHz);
            consumed = plan.frames;
            fraction = plan.nextRemainder;
            rendered += count;
            hopRemaining -= count;
        }
    }

    void resetInternal(TimePitchResetReason reason) noexcept {
        // Both outputSeek paths reset Signalsmith before pre-roll. Invalidate its timeline here,
        // without clearing the same large spectral buffers twice or clearing unused neutral DSP.
        primeOutputOffset = 0U;
        inputFrameRemainder = 0.0;
        tuningTransitionFramesRemaining = 0U;
        if (timelineState == TimePitchTimelineState::Processed) {
            timelineState = TimePitchTimelineState::PrimeRequired;
        }
        saturatingIncrement(generation);
        saturatingIncrement(resetCount);
        switch (reason) {
            case TimePitchResetReason::Discontinuity:
                saturatingIncrement(discontinuityCount);
                break;
            case TimePitchResetReason::Seek:
                saturatingIncrement(seekCount);
                break;
            case TimePitchResetReason::Explicit:
            case TimePitchResetReason::ControlModeChange:
                break;
        }
    }

    std::uint32_t sampleRateHz;
    std::size_t maximumOutputFrames;
    std::size_t maximumInputFrames;
    std::size_t maximumPrimeInputFrames{0};
    std::size_t channelCount;
    std::size_t interleavedStride;
    std::size_t channelCapacity;
    signalsmith::stretch::SignalsmithStretch<float> stretch;
    WaveformOverlap waveform;
    VoicedEnvelope voice;
    std::size_t hopRemaining = 0;
    std::vector<std::vector<float>> inputChannels;
    std::vector<std::vector<float>> outputChannels;
    std::vector<float *> planarInput;
    std::vector<float *> planarOutput;

    float tempo{1.0F};
    float pitchSemitones{0.0F};
    double inputFrameRemainder{0.0};
    TimePitchTimelineState timelineState{TimePitchTimelineState::DirectVirgin};
    bool processedTimelineActivated{false};
    std::size_t configuredAnalysisBlockFrames{0};
    std::size_t configuredAnalysisIntervalFrames{0};
    std::size_t configuredInputLatencyFrames{0};
    std::size_t configuredOutputLatencyFrames{0};
    std::size_t primeOutputOffset{0};
    std::size_t tuningTransitionFramesRemaining{0};

    std::uint64_t generation{0};
    std::uint64_t processCalls{0};
    std::uint64_t bypassCalls{0};
    std::uint64_t inputFramesConsumed{0};
    std::uint64_t outputFramesProduced{0};
    std::uint64_t exactBypassFrames{0};
    std::uint64_t primeCount{0};
    std::uint64_t primeLookaheadFramesConsumed{0};
    std::uint64_t resetCount{0};
    std::uint64_t discontinuityCount{0};
    std::uint64_t seekCount{0};
    std::uint64_t controlUpdateCount{0};
    std::uint64_t clampedControlUpdateCount{0};
    std::uint64_t rejectedControlUpdateCount{0};
    std::uint64_t rejectedProcessCount{0};
    std::uint64_t nonFiniteInputSampleCount{0};
    std::uint64_t nonFiniteOutputSampleCount{0};
};

TimePitchProcessor::TimePitchProcessor(
    std::uint32_t sampleRateHz,
    std::size_t maximumOutputFrames,
    std::size_t channelCount,
    std::size_t interleavedStride)
    : mImpl(std::make_unique<Impl>(sampleRateHz, maximumOutputFrames, channelCount, interleavedStride)) {}

TimePitchProcessor::~TimePitchProcessor() = default;

bool TimePitchProcessor::setControls(
    float requestedTempo,
    float requestedPitchSemitones,
    bool preserveProcessedTimeline) noexcept {
    saturatingIncrement(mImpl->controlUpdateCount);
    if (!std::isfinite(requestedTempo) || !std::isfinite(requestedPitchSemitones)) {
        saturatingIncrement(mImpl->rejectedControlUpdateCount);
        return false;
    }

    const float appliedTempo = std::clamp(requestedTempo, kMinimumTempo, kMaximumTempo);
    const float appliedPitch = std::clamp(
        requestedPitchSemitones,
        kMinimumPitchSemitones,
        kMaximumPitchSemitones);
    const bool exactRequest =
        appliedTempo == requestedTempo && appliedPitch == requestedPitchSemitones;
    if (!exactRequest) saturatingIncrement(mImpl->clampedControlUpdateCount);

    const bool pitchChanged = mImpl->pitchSemitones != appliedPitch;
    const bool tuningChanged = mImpl->tempo != appliedTempo || pitchChanged;
    if (mImpl->primeOutputOffset != 0U && tuningChanged) {
        mImpl->resetInternal(TimePitchResetReason::ControlModeChange);
    }

    if (mImpl->timelineState == TimePitchTimelineState::Processed && tuningChanged) {
        // A split analysis interval may still finish after the edit. Its previous synthesis
        // can contribute across one full overlap-add window after that interval.
        mImpl->tuningTransitionFramesRemaining =
            mImpl->configuredAnalysisIntervalFrames + mImpl->configuredAnalysisBlockFrames;
    }
    mImpl->tempo = appliedTempo;
    mImpl->pitchSemitones = appliedPitch;
    const bool nowNeutral = controlsAreNeutral(appliedTempo, appliedPitch);

    if (mImpl->timelineState == TimePitchTimelineState::DirectVirgin &&
        (!nowNeutral || preserveProcessedTimeline)) {
        mImpl->resetInternal(TimePitchResetReason::ControlModeChange);
        mImpl->timelineState = TimePitchTimelineState::PrimeRequired;
    } else if (
        mImpl->timelineState == TimePitchTimelineState::PrimeRequired &&
        !mImpl->processedTimelineActivated && nowNeutral && !preserveProcessedTimeline) {
        // A never-activated request may be cancelled without sacrificing virgin direct bypass.
        mImpl->resetInternal(TimePitchResetReason::ControlModeChange);
        mImpl->timelineState = TimePitchTimelineState::DirectVirgin;
    }
    // Processed remains processed at neutral. Signalsmith supports continuous pitch automation.
    if (pitchChanged) mImpl->applyTransposeSemitones(appliedPitch);
    return exactRequest;
}

std::size_t TimePitchProcessor::requiredInputFrames(
    std::size_t requestedOutputFrames) const noexcept {
    if (requestedOutputFrames > mImpl->maximumOutputFrames) {
        return mImpl->maximumInputFrames + 1U;
    }
    return mImpl->inputPlan(requestedOutputFrames).frames;
}

TimePitchPrimeRequirements TimePitchProcessor::primeRequirements() const noexcept {
    if (mImpl->timelineState != TimePitchTimelineState::PrimeRequired) {
        return {
            .lookaheadInputFrames = 0,
            .nextInputOffsetFrames = 0,
            .preparedOutputLatencyFrames = 0,
            .tempo = mImpl->tempo,
            .pitchSemitones = mImpl->pitchSemitones,
        };
    }
    const std::size_t lookahead = static_cast<std::size_t>(
        mImpl->stretch.outputSeekLength(mImpl->tempo));
    return {
        .lookaheadInputFrames = lookahead,
        .nextInputOffsetFrames = lookahead,
        .preparedOutputLatencyFrames = mImpl->configuredOutputLatencyFrames,
        .tempo = mImpl->tempo,
        .pitchSemitones = mImpl->pitchSemitones,
        .inProgress = mImpl->primeOutputOffset != 0U,
    };
}

TimePitchPrimeResult TimePitchProcessor::prime(
    const float *interleavedLookahead,
    std::size_t availableLookaheadFrames,
    std::size_t maximumPrerollOutputFrames) noexcept {
    if (mImpl->timelineState != TimePitchTimelineState::PrimeRequired) {
        return {TimePitchPrimeStatus::NotRequired, 0, 0};
    }
    const TimePitchPrimeRequirements requirements = primeRequirements();
    if (!requirements.inProgress && availableLookaheadFrames < requirements.lookaheadInputFrames) {
        return {TimePitchPrimeStatus::InsufficientLookahead, 0, 0};
    }
    if (!requirements.inProgress && requirements.lookaheadInputFrames != 0 && interleavedLookahead == nullptr) {
        return {TimePitchPrimeStatus::InvalidBuffer, 0, 0};
    }
    if (requirements.lookaheadInputFrames > mImpl->maximumPrimeInputFrames) {
        return {TimePitchPrimeStatus::ProcessingFailure, 0, 0};
    }

    for (std::size_t frame = 0; !requirements.inProgress && frame < requirements.lookaheadInputFrames; ++frame) {
        for (std::size_t channel = 0; channel < mImpl->channelCount; ++channel) {
            const float sample =
                interleavedLookahead[frame * mImpl->interleavedStride + channel];
            // The spectral energy/interpolation path uses float intermediates. This deliberately
            // generous domain preserves stem headroom while bounding squared FFT energy.
            if (std::isfinite(sample) && std::abs(sample) > TimePitchProcessor::kMaximumSpectralInputMagnitude) {
                return {TimePitchPrimeStatus::ProcessingFailure, 0, 0};
            }
            if (std::isfinite(sample)) {
                mImpl->inputChannels[channel][frame] = sample;
            } else {
                mImpl->inputChannels[channel][frame] = 0.0F;
                saturatingIncrement(mImpl->nonFiniteInputSampleCount);
            }
        }
    }
    if (!requirements.inProgress) {
        mImpl->voice = {};
        mImpl->voice.observe(mImpl->planarInput[0], mImpl->planarInput[mImpl->channelCount > 1U ? 1U : 0U],
            requirements.lookaheadInputFrames, mImpl->sampleRateHz);
        mImpl->applyEnvelope();
        mImpl->hopRemaining = 0;
        mImpl->waveform.prime(mImpl->planarInput.data(), requirements.lookaheadInputFrames,
            mImpl->channelCount, mImpl->tempo, mImpl->pitchSemitones, mImpl->voice.voicedPeriod());
    }
    try {
        if (maximumPrerollOutputFrames == 0U && !requirements.inProgress) {
            mImpl->stretch.outputSeek(mImpl->planarInput,
                static_cast<int>(requirements.lookaheadInputFrames));
        } else {
            const auto remaining = mImpl->configuredOutputLatencyFrames - mImpl->primeOutputOffset;
            const auto frames = maximumPrerollOutputFrames == 0U ? remaining :
                std::min(remaining, maximumPrerollOutputFrames);
            mImpl->stretch.outputSeekStep(mImpl->planarInput,
                static_cast<int>(requirements.lookaheadInputFrames),
                static_cast<int>(mImpl->primeOutputOffset), static_cast<int>(frames));
            mImpl->primeOutputOffset += frames;
            if (mImpl->primeOutputOffset < mImpl->configuredOutputLatencyFrames) {
                return {TimePitchPrimeStatus::InProgress, 0U, 0U};
            }
        }
    } catch (...) {
        mImpl->resetInternal(TimePitchResetReason::Discontinuity);
        mImpl->timelineState = TimePitchTimelineState::PrimeRequired;
        return {TimePitchPrimeStatus::ProcessingFailure, 0, 0};
    }
    mImpl->inputFrameRemainder = 0.0;
    mImpl->primeOutputOffset = 0U;
    mImpl->timelineState = TimePitchTimelineState::Processed;
    mImpl->processedTimelineActivated = true;
    saturatingIncrement(mImpl->primeCount);
    saturatingAdd(mImpl->primeLookaheadFramesConsumed, requirements.lookaheadInputFrames);
    return {
        TimePitchPrimeStatus::Ok,
        requirements.lookaheadInputFrames,
        requirements.nextInputOffsetFrames,
    };
}

TimePitchProcessResult TimePitchProcessor::process(
    const float *interleavedInput,
    std::size_t availableInputFrames,
    float *interleavedOutput,
    std::size_t outputCapacityFrames,
    std::size_t requestedOutputFrames) noexcept {
    saturatingIncrement(mImpl->processCalls);
    const auto reject = [this](TimePitchProcessStatus status) noexcept {
        saturatingIncrement(mImpl->rejectedProcessCount);
        return TimePitchProcessResult{status, 0, 0};
    };

    if (requestedOutputFrames > outputCapacityFrames ||
        requestedOutputFrames > mImpl->maximumOutputFrames) {
        return reject(TimePitchProcessStatus::OutputCapacityExceeded);
    }
    if (requestedOutputFrames == 0) return {};
    if (interleavedOutput == nullptr) return reject(TimePitchProcessStatus::InvalidBuffer);
    if (mImpl->timelineState == TimePitchTimelineState::PrimeRequired) {
        return reject(TimePitchProcessStatus::PrimeRequired);
    }

    const Impl::InputPlan plan = mImpl->inputPlan(requestedOutputFrames);
    if (plan.frames > mImpl->maximumInputFrames || plan.frames > availableInputFrames) {
        return reject(TimePitchProcessStatus::InsufficientInput);
    }
    if (plan.frames != 0 && interleavedInput == nullptr) {
        return reject(TimePitchProcessStatus::InvalidBuffer);
    }

    if (mImpl->timelineState == TimePitchTimelineState::DirectVirgin) {
        // memmove preserves every float bit, including signed zero, and permits in-place rendering.
        std::memmove(
            interleavedOutput,
            interleavedInput,
            requestedOutputFrames * mImpl->interleavedStride * sizeof(float));
        if (mImpl->channelCount != mImpl->interleavedStride) {
            for (std::size_t frame = 0U; frame < requestedOutputFrames; ++frame) {
                std::fill_n(interleavedOutput + frame * mImpl->interleavedStride + mImpl->channelCount,
                    mImpl->interleavedStride - mImpl->channelCount, 0.0F);
            }
        }
        mImpl->inputFrameRemainder = plan.nextRemainder;
        saturatingIncrement(mImpl->bypassCalls);
        saturatingAdd(mImpl->exactBypassFrames, requestedOutputFrames);
        saturatingAdd(mImpl->inputFramesConsumed, plan.frames);
        saturatingAdd(mImpl->outputFramesProduced, requestedOutputFrames);
        return {TimePitchProcessStatus::Ok, plan.frames, requestedOutputFrames, true};
    }

    for (std::size_t frame = 0; frame < plan.frames; ++frame) {
        for (std::size_t channel = 0; channel < mImpl->channelCount; ++channel) {
            const float sample = interleavedInput[frame * mImpl->interleavedStride + channel];
            if (std::isfinite(sample) && std::abs(sample) > TimePitchProcessor::kMaximumSpectralInputMagnitude) {
                return reject(TimePitchProcessStatus::ProcessingFailure);
            }
            if (std::isfinite(sample)) {
                mImpl->inputChannels[channel][frame] = sample;
            } else {
                mImpl->inputChannels[channel][frame] = 0.0F;
                saturatingIncrement(mImpl->nonFiniteInputSampleCount);
            }
        }
    }
    try {
        mImpl->renderIntervals(requestedOutputFrames);
    } catch (...) {
        mImpl->resetInternal(TimePitchResetReason::Discontinuity);
        return reject(TimePitchProcessStatus::ProcessingFailure);
    }

    for (std::size_t frame = 0; frame < requestedOutputFrames; ++frame) {
        for (std::size_t channel = 0; channel < mImpl->channelCount; ++channel) {
            float sample = mImpl->outputChannels[channel][frame];
            if (!std::isfinite(sample)) {
                sample = 0.0F;
                saturatingIncrement(mImpl->nonFiniteOutputSampleCount);
            }
            interleavedOutput[frame * mImpl->interleavedStride + channel] = sample;
        }
        std::fill_n(interleavedOutput + frame * mImpl->interleavedStride + mImpl->channelCount,
            mImpl->interleavedStride - mImpl->channelCount, 0.0F);
    }

    mImpl->inputFrameRemainder = plan.nextRemainder;
    saturatingAdd(mImpl->inputFramesConsumed, plan.frames);
    saturatingAdd(mImpl->outputFramesProduced, requestedOutputFrames);
    const bool tuningSettled = mImpl->tuningTransitionFramesRemaining == 0U;
    mImpl->tuningTransitionFramesRemaining -= std::min(
        mImpl->tuningTransitionFramesRemaining, requestedOutputFrames);
    return {TimePitchProcessStatus::Ok, plan.frames, requestedOutputFrames, tuningSettled};
}

void TimePitchProcessor::reset(TimePitchResetReason reason) noexcept {
    mImpl->resetInternal(reason);
}

void TimePitchProcessor::onDiscontinuity() noexcept {
    reset(TimePitchResetReason::Discontinuity);
}

void TimePitchProcessor::onSeek() noexcept {
    reset(TimePitchResetReason::Seek);
}

TimePitchDiagnostics TimePitchProcessor::diagnostics() const noexcept {
    const bool bypass = mImpl->timelineState == TimePitchTimelineState::DirectVirgin;
    return {
        .sampleRateHz = mImpl->sampleRateHz,
        .maximumOutputFrames = mImpl->maximumOutputFrames,
        .maximumInputFrames = mImpl->maximumInputFrames,
        .activeChannelCount = static_cast<std::size_t>(mImpl->stretch.activeChannels()),
        .channelCapacity = mImpl->channelCapacity,
        .tempo = mImpl->tempo,
        .pitchSemitones = mImpl->pitchSemitones,
        .transposeTonalityLimitHz = kTransposeTonalityLimitHz,
        .exactBypass = bypass,
        .timelineState = mImpl->timelineState,
        .processedTimelineActivated = mImpl->processedTimelineActivated,
        .configuredAnalysisBlockFrames = mImpl->configuredAnalysisBlockFrames,
        .configuredAnalysisIntervalFrames = mImpl->configuredAnalysisIntervalFrames,
        .configuredInputLatencyFrames = mImpl->configuredInputLatencyFrames,
        .configuredOutputLatencyFrames = mImpl->configuredOutputLatencyFrames,
        .activeInputLatencyFrames = bypass ? 0U : mImpl->configuredInputLatencyFrames,
        .activeOutputLatencyFrames = bypass ? 0U : mImpl->configuredOutputLatencyFrames,
        .generation = mImpl->generation,
        .processCalls = mImpl->processCalls,
        .bypassCalls = mImpl->bypassCalls,
        .inputFramesConsumed = mImpl->inputFramesConsumed,
        .outputFramesProduced = mImpl->outputFramesProduced,
        .exactBypassFrames = mImpl->exactBypassFrames,
        .primeCount = mImpl->primeCount,
        .primeLookaheadFramesConsumed = mImpl->primeLookaheadFramesConsumed,
        .resetCount = mImpl->resetCount,
        .discontinuityCount = mImpl->discontinuityCount,
        .seekCount = mImpl->seekCount,
        .controlUpdateCount = mImpl->controlUpdateCount,
        .clampedControlUpdateCount = mImpl->clampedControlUpdateCount,
        .rejectedControlUpdateCount = mImpl->rejectedControlUpdateCount,
        .rejectedProcessCount = mImpl->rejectedProcessCount,
        .nonFiniteInputSampleCount = mImpl->nonFiniteInputSampleCount,
        .nonFiniteOutputSampleCount = mImpl->nonFiniteOutputSampleCount,
    };
}

bool TimePitchProcessor::setActiveChannelCount(std::size_t count) noexcept {
    if (count == 0U || count > mImpl->channelCapacity) return false;
    if (count == mImpl->channelCount) return true;
    if (!mImpl->stretch.setActiveChannels(static_cast<int>(count))) return false;
    for (auto channel = mImpl->channelCount; channel < count; ++channel) {
        mImpl->waveform.activate(channel);
        std::fill(mImpl->inputChannels[channel].begin(), mImpl->inputChannels[channel].end(), 0.0F);
        std::fill(mImpl->outputChannels[channel].begin(), mImpl->outputChannels[channel].end(), 0.0F);
    }
    mImpl->channelCount = count;
    return true;
}

std::size_t TimePitchProcessor::channelCount() const noexcept {
    return mImpl->channelCount;
}

}  // namespace stemwise::audio::engine
