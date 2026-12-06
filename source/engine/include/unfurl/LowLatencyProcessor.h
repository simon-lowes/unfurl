#pragma once

#include <unfurl/ApplyPath.h>
#include <unfurl/FilterBank.h>
#include <unfurl/Fft.h>

#include <memory>
#include <vector>

namespace unfurl
{
    /** The Low latency apply path: the same analysis and gains as Normal (an STFT watching the
        input on the side), applied by a bank of minimum-phase biquads (FilterBank) instead of
        in the STFT. The audio never waits for a frame, so the latency is zero; the gains
        simply arrive a little later than Normal's would. prepare() allocates; process() is
        real-time safe. */
    class LowLatencyProcessor final : public ApplyPath
    {
    public:
        void prepare (double sampleRate, std::size_t fftSize, const BandLayout::Config& bands = {});
        void reset() noexcept override;

        std::size_t latency() const noexcept override { return 0; }

        const FilterBankDesign& filterDesign() const noexcept { return design; }
        const FilterBankChannel& filters (std::size_t ch) const noexcept { return banks[ch]; }

    private:
        void run (float* const* channels, const float* const* key, std::size_t numChannels, std::size_t numSamples) noexcept UNFURL_NONBLOCKING override;
        void analyseFrame (std::size_t numChannels) noexcept;

        std::unique_ptr<Fft> fft;
        FilterBankDesign design;
        std::array<FilterBankChannel, maxChannels> banks;

        std::vector<float> hann, frame, spectrum, filterGains;
        std::array<std::vector<float>, maxChannels> ring;
        std::size_t size = 0, mask = 0, hop = 0, pos = 0, sinceHop = 0;
    };
} // namespace unfurl
