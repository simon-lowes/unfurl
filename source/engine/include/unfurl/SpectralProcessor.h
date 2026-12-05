#pragma once

#include <unfurl/ApplyPath.h>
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

        Minimum phase (off by default, as in earlier betas) turns each frame's gain curve
        into its minimum-phase equivalent (same magnitude, via the real cepstrum) before it
        is applied, so a correction rings only after a transient, never before it. The
        latency stays the FFT size: the frame still has to be heard in full.

        Channels are analysed together (linked, one set of gains) or each on its own.
        prepare() allocates; process() is real-time safe. */
    class SpectralProcessor final : public ApplyPath
    {
    public:
        void prepare (double sampleRate, std::size_t fftSize, const BandLayout::Config& bands = {});
        void reset() noexcept override;

        std::size_t latency() const noexcept override { return size; }

        void setMinimumPhase (bool shouldUseMinimumPhase) noexcept { minimumPhase = shouldUseMinimumPhase; }
        bool isMinimumPhase() const noexcept { return minimumPhase; }
        std::size_t fftSize() const noexcept { return size; }

    private:
        void run (float* const* channels, const float* const* key, std::size_t numChannels, std::size_t numSamples) noexcept UNFURL_NONBLOCKING override;
        void processFrame (std::size_t numChannels) noexcept;
        void makeMinimumPhase (const std::vector<float>& gainsDb, std::vector<float>& complexGains) noexcept;

        std::unique_ptr<Fft> fft;

        std::vector<float> hann, sqrtHann, raw, rawKey, windowed;
        // keyRing holds what is analysed: the input itself, or the key when there is one.
        std::array<std::vector<float>, maxChannels> inRing, keyRing, outRing, spectrum;
        std::vector<float> analysisSpectrum;

        // Minimum phase: the cepstrum's work buffers and each group's complex gains.
        std::vector<float> logMagnitude, cepstrum;
        std::array<std::vector<float>, maxChannels> complexGains;
        bool minimumPhase = false;

        std::size_t size = 0, hop = 0, pos = 0, sinceHop = 0;
    };
} // namespace unfurl
