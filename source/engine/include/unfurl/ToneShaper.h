#pragma once

#include <unfurl/Colour.h>
#include <unfurl/DelayLine.h>
#include <unfurl/LowLatencyProcessor.h>
#include <unfurl/Ramp.h>
#include <unfurl/Realtime.h>
#include <unfurl/SpectralProcessor.h>

#include <array>
#include <vector>

namespace unfurl
{
    enum class Quality
    {
        lowLatency = 0,
        normal = 1,
        high = 2
    };

    /** Every control the engine takes, in its natural units. */
    struct ToneShaperParameters
    {
        float amount = 0.5f;          // 0 to 1
        TargetHandles handles {};     // dB each
        Speed speed = Speed::medium;
        float speedFine = 0.0f;       // -1 (slower) to 1 (faster)
        float squashDb = 0.0f;        // Squash range, 0 (off) to 12 dB
        float squashCharacter = 0.5f; // 0 gentle to 1 firm
        float colour = 0.0f;          // 0 (off) to 1
        Quality quality = Quality::normal;
        float mix = 1.0f;             // 0 (dry) to 1 (wet)
        float outputDb = 0.0f;
    };

    /** The whole of Unfurl's processing for up to two channels: the adaptive apply path for
        the chosen quality, Colour, then mix with the latency-compensated dry signal and
        output gain.
        prepare() allocates everything; process() is real-time safe. */
    class ToneShaper
    {
    public:
        static constexpr std::size_t maxChannels = 2;

        /** The FFT size of the Normal and High paths at a sample rate (2048 and 4096 at 44.1
            and 48 kHz, scaled with the rate so the resolution in Hz stays about the same). */
        static std::size_t fftSizeFor (Quality quality, double sampleRate) noexcept;

        void prepare (double sampleRate, int maximumBlockSize, int numChannels);
        void reset() noexcept;

        void setParameters (const ToneShaperParameters& parameters) noexcept;
        const ToneShaperParameters& parameters() const noexcept { return params; }

        void process (float* const* channels, int numChannels, int numSamples) noexcept UNFURL_NONBLOCKING;

        /** The latency of the current quality, in samples. */
        int latencySamples() const noexcept;

        /** The apply path running now (its cores hold the latest analysis and gains). */
        const ApplyPath& activePath() const noexcept { return *active; }

    private:
        ApplyPath& pathFor (Quality q) noexcept;

        ToneShaperParameters params;
        LowLatencyProcessor lowLatency;
        SpectralProcessor normal, high;
        ApplyPath* active = &normal;
        Colour colour;

        std::array<DelayLine, maxChannels> dryDelay;
        std::array<std::vector<float>, maxChannels> dry;
        Ramp mix, output;
        double rate = 48000.0;
        int maxBlock = 0;
    };
} // namespace unfurl
