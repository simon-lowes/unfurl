#pragma once

#include <unfurl/AdaptiveCore.h>
#include <unfurl/Fft.h>
#include <unfurl/Realtime.h>

#include <array>
#include <memory>
#include <vector>

namespace unfurl
{
    /** The Normal and High quality apply path: a weighted overlap-add STFT (square-root Hann
        analysis and synthesis windows, hop of a quarter of the FFT size) that analyses each
        frame and multiplies its spectrum by the resulting smooth, real (zero-phase) gain
        curve. With every gain at 0 dB the output is the input delayed by exactly the FFT
        size, which is the latency it reports.

        Channels are analysed together (linked, one set of gains) or each on its own.
        prepare() allocates; process() is real-time safe. */
    class SpectralProcessor
    {
    public:
        static constexpr std::size_t maxChannels = 2;

        void prepare (double sampleRate, std::size_t fftSize, const BandLayout::Config& bands = {});
        void reset() noexcept;

        void setLinked (bool shouldLink) noexcept { linked = shouldLink; }
        void setTimes (AnalysisTimes times) noexcept;
        void setAmount (float amount) noexcept;
        void setHandles (const TargetHandles& handles) noexcept;
        void setSquash (float rangeDb, float character) noexcept;

        void process (float* const* channels, std::size_t numChannels, std::size_t numSamples) noexcept UNFURL_NONBLOCKING;

        std::size_t latency() const noexcept { return size; }
        std::size_t fftSize() const noexcept { return size; }

        /** The core channel ch is analysed by (all channels share core 0 when linked). */
        const AdaptiveCore& core (std::size_t ch = 0) const noexcept { return cores[linked ? 0 : ch]; }

        /** Counts frames processed, so a reader on another thread can see something new. */
        std::size_t framesProcessed() const noexcept { return frameCount; }

    private:
        void processFrame (std::size_t numChannels) noexcept;

        std::array<AdaptiveCore, maxChannels> cores;
        std::unique_ptr<Fft> fft;

        std::vector<float> hann, sqrtHann, raw, windowed;
        std::array<std::vector<float>, maxChannels> inRing, outRing, spectrum;
        std::vector<float> analysisSpectrum;

        std::size_t size = 0, hop = 0, pos = 0, sinceHop = 0, frameCount = 0;
        bool linked = true;
    };
} // namespace unfurl
