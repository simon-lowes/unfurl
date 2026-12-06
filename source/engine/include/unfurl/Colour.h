#pragma once

#include <unfurl/Biquad.h>
#include <unfurl/Oversampler.h>
#include <unfurl/Realtime.h>

#include <array>
#include <cstddef>

namespace unfurl
{
    /** Colour: band-weighted soft saturation for warmth.

        The signal is oversampled four times (polyphase IIR half-bands, so aliasing is
        measured below -100 dB), split into three Linkwitz-Riley bands at 200 Hz and 2.5 kHz,
        and each band driven into an asymmetric tanh curve normalised to unity gain at low
        level: the low band hardest (with a little asymmetry, for even harmonics), the mids
        less and the top barely, so it thickens without fizz. A slow loudness match (half a
        second, linked across channels) keeps the output level where the input was.

        The dry signal (for Mix, and later Delta) goes through the same oversampling and the
        crossover's allpass phase, undriven, so the two stay phase-aligned and mixing them
        never combs. At Colour 0 the stage is bypassed exactly; turning it on or off
        crossfades over 20 ms. prepare() allocates nothing large; process() is real-time safe. */
    class Colour
    {
    public:
        static constexpr std::size_t maxChannels = 2;
        static constexpr float minDriveDb = -24.0f;
        static constexpr float maxDriveDb = 24.0f;
        static constexpr float lowCrossoverHz = 200.0f;
        static constexpr float highCrossoverHz = 2500.0f;

        /** Drive weight and asymmetry (tanh bias) per band: low, mid, high. */
        static constexpr std::array<float, 3> bandWeights { 1.0f, 0.7f, 0.25f };
        static constexpr std::array<float, 3> bandBias { 0.2f, 0.1f, 0.0f };

        void prepare (double sampleRate);
        void reset() noexcept;

        /** 0 (off) to 1 (24 dB of drive in the low band). Just above 0 the curve is linear. */
        void setAmount (float amount) noexcept;
        float amount() const noexcept { return colour; }

        /** Colours wet in place and puts dry through the matching linear path in place. Either
            may be null for none. */
        void process (float* const* wet, float* const* dry, std::size_t numChannels, std::size_t numSamples) noexcept UNFURL_NONBLOCKING;

        bool isActive() const noexcept { return blend > 0.0f || target > 0.0f; }

        /** The saturating curve of one band at a drive (linear gain): unity slope at zero. */
        static double saturate (double x, double drive, double bias) noexcept;

    private:
        struct Channel
        {
            Oversampler4x wetOs, dryOs;
            std::array<Biquad, 2> lp1, hp1, lp2, hp2;
            Biquad lowAllpass, dryAllpass1, dryAllpass2;
            double wetDc = 0.0, wetDcIn = 0.0, dryDc = 0.0, dryDcIn = 0.0, measureDc = 0.0, measureDcIn = 0.0;
        };

        void resetChannel (Channel& c) noexcept;
        float colourSample (Channel& c, float x) noexcept;
        float linearSample (Channel& c, float x) noexcept;
        double shape (double x, std::size_t band) const noexcept;
        void colourPair (Channel& c, Channel& d, float x, float w, float& yc, float& yd) noexcept;
        void linearPair (Channel& c, Channel& d, float x, float w, float& yc, float& yd) noexcept;

        std::array<Channel, maxChannels> channels;
        double rate = 48000.0;
        double dcCoeff = 0.999;

        float colour = 0.0f, target = 0.0f, blend = 0.0f, blendStep = 0.001f;
        std::array<double, 3> drive { 1.0, 1.0, 1.0 };
        std::array<double, 3> bias { 0.0, 0.0, 0.0 };
        std::array<double, 3> tanhBias { 0.0, 0.0, 0.0 };   // tanh (bias), per band
        std::array<double, 3> slope { 1.0, 1.0, 1.0 };      // drive (1 - tanh^2 bias): saturate()'s divisor

        // Loudness match: mean powers in and out, and the gain between them.
        double powerIn = 0.0, powerOut = 0.0, powerCoeff = 0.9999;
        float makeUp = 1.0f;
    };
} // namespace unfurl
