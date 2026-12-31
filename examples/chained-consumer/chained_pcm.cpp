// Deterministic synthetic integration fixture for ElasticAudioDSP and StemBus 0.1.0.
// No recordings, plugins, audio devices or private project code.
#include <native_engine/dsp/TimePitchProcessor.h>
#include <StemwiseMixer.h>
#include <LateStemMixer.h>
#include <FinalPcmFrameTag.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <iomanip>
#include <numbers>
#include <stdexcept>
#include <vector>

using namespace stemwise::audio;
using namespace stemwise::audio::engine;

namespace {
constexpr unsigned rate = 48000;
constexpr std::uint32_t inputQuantum = 2048, outputQuantum = 256;
constexpr std::size_t outputFrames = 16384, missingAt = 8192;
constexpr std::uint32_t stemCount = 2, transitionFrames = 240;
constexpr std::uint32_t allReady = stemwiseRequiredStemMask(stemCount);
constexpr float tempo = 0.875F, pitch = 2.0F, master = 0.8F;
constexpr std::uint64_t token = 1, generation = 1;

void require(bool passed, const char* message) {
    if (!passed) throw std::runtime_error(message);
}

double sourcePosition(std::size_t out) { return static_cast<double>(out) * 7.0 / 8.0; }

// Produce aligned diagnostic oscillators and their known sum, then pack them
// using the real pre-DSP API. Missing source coverage is supplied by the
// caller; the ready mask later prevents the callback from exposing a partial mix.
void supply(StemwiseMixer& worker, std::size_t at, std::uint32_t count,
            bool missing, float* destination) {
    require(count <= inputQuantum, "input quantum");
    std::array<float, inputQuantum * 2> original{}, first{}, second{};
    for (std::size_t i = 0; i < count; ++i) {
        const double t = static_cast<double>(at + i) / rate;
        const float a = 0.09F * static_cast<float>(std::sin(2 * std::numbers::pi * 173 * t));
        const float b = 0.06F * static_cast<float>(std::sin(2 * std::numbers::pi * 317 * t));
        first[2*i] = a; first[2*i+1] = 0.6F*a;
        second[2*i] = 0.5F*b; second[2*i+1] = b;
        original[2*i] = first[2*i] + second[2*i];
        original[2*i+1] = first[2*i+1] + second[2*i+1];
    }
    PreDspRenderBlock block{};
    block.original = {original.data(), count};
    block.stems[0] = {first.data(), count};
    if (!missing) block.stems[1] = {second.data(), count};
    block.frameCount = count;
    block.timelineStartFrame = static_cast<std::int64_t>(at);
    block.selectionToken = token;
    block.generation = generation;
    require(worker.renderPreDspMultibus(block, destination, count), "pre-DSP stage");
}

int run() {
    // Three active stereo buses (Original plus two stems) in the shared padded music stride.
    TimePitchProcessor dsp(rate, outputQuantum, 2*(stemCount+1), kStemwiseMusicChannelCount);
    require(dsp.setControls(tempo, pitch), "non-neutral DSP controls");
    MixerConfiguration configuration{};
    configuration.sampleRateHz = rate;
    configuration.maximumBlockFrames = inputQuantum;
    StemwiseMixer worker(configuration);

    MixerControlSnapshot settings{};
    settings.sourceMode = MixerSourceMode::Stems;
    settings.stemLaneCount = stemCount;
    settings.stems[0].gain = 1.0F;
    settings.stems[1].gain = 0.25F;
    settings.mixHeadroom = master;
    settings.sourceTransitionFrames = transitionFrames;
    settings.metronome.mode = MetronomeMode::BeatGrid;
    settings.metronome.gain = 0.05F;
    require(worker.applyControls(settings), "render controls");
    constexpr std::array<std::int64_t, 3> beats{1792, 7168, 10752};
    constexpr std::array<std::uint8_t, 3> flags{kAuthoredBeatAccent, 0, 0};
    constexpr std::array<std::size_t, 3> expectedOnsets{2048, 8192, 12288};
    require(worker.setBeatGrid(beats.data(), flags.data(), beats.size()), "authored grid");
    const auto endpoint = worker.lateControlEndpoint();
    LateStemMixControlSnapshot finalControls{};
    finalControls.publicationSequence = 1;
    finalControls.generation = generation;
    finalControls.selectionToken = token;
    finalControls.canonicalControlRevision = endpoint.mixerRevision;
    finalControls.sourceIntentRevision = 1;
    finalControls.stemIntentRevision = 1;
    finalControls.sourceMode = LateStemSourceMode::Stems;
    finalControls.requiredStemMask = allReady;
    finalControls.effectiveStemGains = endpoint.effectiveStemGains;
    finalControls.musicGain = endpoint.musicGain;
    finalControls.stemInputGain = endpoint.stemInputGain;
    finalControls.mixHeadroom = endpoint.mixHeadroom;
    finalControls.sourceRampFrames = endpoint.sourceRampFrames;
    finalControls.laneRampFrames = endpoint.laneRampFrames;
    finalControls.masterRampFrames = endpoint.masterRampFrames;
    finalControls.gridMetronomeAudible = endpoint.gridMetronomeAudible;
    require(finalControls.valid(), "callback control validity");
    LateStemMixer callback(rate);
    require(callback.applyControl(finalControls, allReady), "callback controls");

    const auto demand = dsp.primeRequirements();
    std::vector<float> primeInput(demand.lookaheadInputFrames * kStemwiseMusicChannelCount);
    for (std::size_t cursor = 0; cursor < demand.lookaheadInputFrames;) {
        const auto count = static_cast<std::uint32_t>(std::min<std::size_t>(
            inputQuantum, demand.lookaheadInputFrames - cursor));
        supply(worker, cursor, count, false, primeInput.data() + cursor * kStemwiseMusicChannelCount);
        cursor += count;
    }
    const auto prime = dsp.prime(primeInput.data(), demand.lookaheadInputFrames);
    require(prime.status == TimePitchPrimeStatus::Ok &&
            prime.nextInputOffsetFrames == demand.lookaheadInputFrames, "DSP prime receipt");

    std::array<float, inputQuantum*kStemwiseMusicChannelCount> input{};
    std::array<float, outputQuantum*kStemwiseMusicChannelCount> processed{};
    std::array<float, outputQuantum*kStemwiseMultibusStride> payload{};
    std::array<float, outputQuantum*2> stereo{};
    std::array<OutputTimelineFrameTag, outputQuantum> tags{};
    const std::array<std::size_t, 4> blockSizes{97,256,133,61};
    std::size_t sourceRead = prime.nextInputOffsetFrames, output = 0, blockIndex = 0;
    std::vector<std::size_t> onsets;
    std::size_t readyChecks = 0, fallbackChecks = 0;
    double maxReadyError = 0.0, maxFallbackError = 0.0, readyDifference = 0.0;
    std::array<float, 2> lastMusic{};
    double transitionBoundaryError = 0.0;
    long double outputEnergy = 0;
    while (output < outputFrames) {
        const bool missing = output >= missingAt;
        const auto phaseEnd = missing ? outputFrames : missingAt;
        const auto count = static_cast<std::uint32_t>(
            std::min(blockSizes[blockIndex++ % blockSizes.size()], phaseEnd-output));
        const auto wanted = dsp.requiredInputFrames(count);
        require(wanted > 0 && wanted <= inputQuantum, "DSP input demand");
        supply(worker, sourceRead, static_cast<std::uint32_t>(wanted), missing, input.data());
        const auto result = dsp.process(input.data(), wanted, processed.data(), outputQuantum, count);
        require(result.status == TimePitchProcessStatus::Ok &&
                result.inputFramesConsumed == wanted && result.outputFramesProduced == count,
                "DSP exact process receipt");
        sourceRead += result.inputFramesConsumed;
        // The priming read-ahead is separately tracked; it does not move the authored
        // source interval. The logical source clock advances at the requested ratio.
        require(sourceRead - prime.nextInputOffsetFrames ==
                static_cast<std::size_t>(sourcePosition(output+count)), "source/output frame accounting");
        PostDspMultibusRenderBlock post{processed.data(), count,
            static_cast<std::int64_t>(output),
            {sourcePosition(output), sourcePosition(output+count)}, token, generation};
        require(worker.renderPostDspMultibus(post, payload.data(), outputQuantum), "post-DSP stage");
        std::fill(tags.begin(), tags.end(), OutputTimelineFrameTag{});
        require(callback.mix(payload.data(), count, missing ? allReady & ~2U : allReady, stereo.data(),
                             nullptr, tags.data(), finalControls.gridMetronomeAudible),
                "callback stereo stage");

        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t frame = output+i;
            const float* actualPayload = payload.data() + i*kStemwiseMultibusStride;
            if (actualPayload[kStemwiseMultibusMetronomeClickOnset] == kStemwiseMetronomeBeatOnset)
                onsets.push_back(frame);
            const float envelope = actualPayload[kStemwiseMultibusEnvelopeChannel];
            for (std::size_t ch = 0; ch < 2; ++ch) {
                const auto sample = stereo[2*i+ch];
                require(std::isfinite(sample) && std::abs(sample) <= LateStemMixer::kLimiterCeiling,
                        "finite bounded PCM");
                outputEnergy += static_cast<long double>(sample)*sample;
                const auto music = sample - tags[i].metronomeContribution;
                const auto original = actualPayload[stemwiseOriginalChannel(ch)] * master * envelope;
                const auto expectedStems =
                    (actualPayload[stemwiseStemChannel(0,ch)] +
                     0.25F*actualPayload[stemwiseStemChannel(1,ch)]) * master * envelope;
                if (!missing) {
                    maxReadyError = std::max(maxReadyError, std::abs(double(music)-expectedStems));
                    readyDifference += std::abs(double(music)-original);
                    ++readyChecks;
                } else if (frame == missingAt) {
                    transitionBoundaryError =
                        std::max(transitionBoundaryError, std::abs(double(music)-lastMusic[ch]));
                } else if (frame >= missingAt + transitionFrames) {
                    maxFallbackError = std::max(maxFallbackError, std::abs(double(music)-original));
                    ++fallbackChecks;
                }
                lastMusic[ch] = music;
            }
        }
        output += count;
    }

    const auto& mix = callback.diagnostics();
    const auto& render = worker.diagnostics();
    require(sourceRead - prime.nextInputOffsetFrames == 14336, "source frame count");
    require(render.preDspRenderedFrames == sourceRead &&
            dsp.diagnostics().outputFramesProduced == outputFrames &&
            render.postDspRenderedFrames == outputFrames &&
            mix.renderedFrames == outputFrames, "end-to-end count");
    require(render.stemMissingBlocks[1] > 0 && mix.safeOriginalFallbackFrames == outputFrames-missingAt,
            "explicit missing stem and fallback counters");
    require(render.timelineDiscontinuities == 0, "source mapping discontinuity");
    require(onsets == std::vector<std::size_t>(expectedOnsets.begin(), expectedOnsets.end()),
            "authored beat output positions");
    require(readyChecks && fallbackChecks && maxReadyError < 1e-6 &&
            maxFallbackError < 1e-6 && transitionBoundaryError < 1e-6 && readyDifference > 10,
            "gain/fallback PCM oracle");
    require(mix.limiterActiveFrames == 0, "fixture unexpectedly triggered limiter");
    std::cout << std::setprecision(9)
              << "tempo=" << tempo << " pitch_semitones=" << pitch << '\n'
              << "priming_read_frames=" << prime.nextInputOffsetFrames << '\n'
              << "consumed_after_prime=" << sourceRead-prime.nextInputOffsetFrames << '\n'
              << "source_read_total=" << sourceRead << '\n'
              << "post_dsp_frames=" << render.postDspRenderedFrames << '\n'
              << "stereo_frames=" << mix.renderedFrames << '\n'
              << "source_grid_onsets=";
    for (const auto beat : onsets) std::cout << beat << ',';
    std::cout << "\nmissing_stem_blocks=" << render.stemMissingBlocks[1]
              << "\nfallback_frames=" << mix.safeOriginalFallbackFrames
              << "\nready_sample_checks=" << readyChecks
              << "\nfallback_sample_checks=" << fallbackChecks
              << "\nmax_ready_music_error=" << maxReadyError
              << "\nmax_fallback_music_error=" << maxFallbackError
              << "\nfallback_boundary_error=" << transitionBoundaryError
              << "\nmusic_difference_from_original_sum_abs=" << readyDifference
              << "\nfinal_rms=" << std::sqrt(static_cast<double>(outputEnergy/(2*outputFrames)))
              << "\nPASS ElasticAudioDSP -> StemBus chained synthetic PCM fixture\n";
    return 0;
}
}
int main() {
    try { return run(); }
    catch (const std::exception& error) {
        std::cerr << "FAIL chained fixture: " << error.what() << '\n';
        return 1;
    }
}
