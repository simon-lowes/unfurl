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

        Clean (off by default, as in earlier betas) applies the gains through a half-length
        Hann frame zero-padded inside the same FFT, at an eighth of the FFT size per hop, and
        holds the gain curve's impulse response to what fits in the padding (a quarter of the
        FFT size either side of zero; half of it after zero in Minimum phase). With gains that
        don't change, each frame's circular convolution is then a linear one and the frames
        overlap-add to one fixed filter, so a steady tone comes out without the sidebands at
        the hop rate that the standard square-root Hann pair leaves (the filter is otherwise
        periodically time-varying). The analysis, its frames and timing are unchanged, and so
        is the latency; the price is about twice the FFT work and a gain curve smoothed over a
        few bins (the shorter impulse response).

        Look-ahead (on by default, as in earlier betas): each frame's gains shape that same
        frame, so the EQ can move up to the FFT size before the audio it reacts to. Turned off
        (setLookAhead(), AdaptiveCore::setLookAhead()), each frame gets the gains worked out
        four hops earlier, from audio that ends where the frame begins (Clean's half-length
        frame begins at least a quarter of the FFT size after that), so the EQ never moves
        ahead of what it reacts to; it follows a change about the FFT size later. Long-term
        match measures each frame against the gains it then gets, so its trim makes up for the
        delay as well. Nothing else changes, the latency included, and it can be switched while
        playing.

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

        /** Switches the clean apply (see above). Resets the path: change it only while
            nothing plays, or fade around it (ToneShaper does). */
        void setClean (bool shouldBeClean) noexcept;
        bool isClean() const noexcept { return clean; }
        std::size_t fftSize() const noexcept { return size; }

    private:
        void run (float* const* channels, const float* const* key, std::size_t numChannels, std::size_t numSamples) noexcept UNFURL_NONBLOCKING override;
        void processFrame (std::size_t numChannels) noexcept;
        void makeMinimumPhase (const std::vector<float>& gainsDb, std::vector<float>& complexGains) noexcept;
        void analyse (std::size_t numChannels) noexcept;
        void cleanTick (std::size_t numChannels) noexcept;
        void prepareCleanFilter (std::size_t group) noexcept;
        void unwrapInto (const std::vector<float>& ring, std::vector<float>& into) const noexcept;

        std::unique_ptr<Fft> fft;

        std::vector<float> hann, sqrtHann, raw, rawKey, windowed;
        // keyRing holds what is analysed: the input itself, or the key when there is one.
        std::array<std::vector<float>, maxChannels> inRing, keyRing, outRing, spectrum;
        std::vector<float> analysisSpectrum;

        // Minimum phase: the cepstrum's work buffers and each group's complex gains.
        std::vector<float> logMagnitude, cepstrum;
        std::array<std::vector<float>, maxChannels> complexGains;
        bool minimumPhase = false;

        // Clean: the half-length analysis window, the impulse-response tapers (linear: by
        // distance from zero; minimum: from zero onwards), work buffers, each group's filter.
        std::vector<float> hannHalf, taperLinear, taperMinimum, irSpectrum, ir;
        std::array<std::vector<float>, maxChannels> cleanGains;
        std::array<bool, maxChannels> cleanMinimum {};  // the phase each group's filter was made for
        bool clean = false;
        std::size_t tick = 0;

        // The output ring is twice the FFT size so a clean minimum-phase frame (whose output
        // runs a quarter of the FFT size past the standard frame's) has room.
        std::size_t size = 0, hop = 0, pos = 0, outPos = 0, sinceHop = 0;
    };
} // namespace unfurl
