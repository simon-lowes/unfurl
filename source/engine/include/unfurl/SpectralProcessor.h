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

        Channels are analysed together (linked, one set of gains) or each on its own.
        prepare() allocates; process() is real-time safe. */
    class SpectralProcessor final : public ApplyPath
    {
    public:
        void prepare (double sampleRate, std::size_t fftSize, const BandLayout::Config& bands = {});
        void reset() noexcept override;

        void process (float* const* channels, std::size_t numChannels, std::size_t numSamples) noexcept UNFURL_NONBLOCKING override;

        std::size_t latency() const noexcept override { return size; }
        std::size_t fftSize() const noexcept { return size; }

    private:
        void processFrame (std::size_t numChannels) noexcept;

        std::unique_ptr<Fft> fft;

        std::vector<float> hann, sqrtHann, raw, windowed;
        std::array<std::vector<float>, maxChannels> inRing, outRing, spectrum;
        std::vector<float> analysisSpectrum;

        std::size_t size = 0, hop = 0, pos = 0, sinceHop = 0;
    };
} // namespace unfurl
