#pragma once

#include <array>
#include <cstddef>
#include <vector>

namespace unfurl
{
    /** Polyphase IIR half-band filters (Valenzuela and Constantinides, 1983): two chains of
        first-order allpass sections whose outputs, interleaved or averaged, upsample or
        downsample by two with a steep, flat-passband elliptic response and very little delay.

        designCoefficients() computes the allpass coefficients for a number of sections and a
        transition band (normalised to the higher rate: 0.04 at 96 kHz puts the passband edge
        at 20.16 kHz and the stopband from 27.84 kHz). */
    namespace halfband
    {
        std::vector<double> designCoefficients (int numCoefficients, double transition);

        /** One chain of first-order allpass sections running at the lower rate, each
            y[n] = a (x[n] - y[n-1]) + x[n-1]. */
        class AllpassChain
        {
        public:
            void setCoefficients (const double* coefficients, std::size_t count);
            void reset() noexcept;
            double process (double x) noexcept;

            /** x[k] = chains[k]->process (x[k]) for each of N different chains, to the bit,
                with their sections interleaved so none waits on its own recursion alone
                (instantiated for N = 2 and 4). */
            template <std::size_t N>
            static void processChains (const std::array<AllpassChain*, N>& chains, std::array<double, N>& x) noexcept;

        private:
            std::vector<double> a, xState, yState;
        };

        class Upsampler2x
        {
        public:
            void setCoefficients (const std::vector<double>& coefficients);
            void reset() noexcept;

            /** One input sample in, two output samples out. */
            void process (double x, double& out0, double& out1) noexcept;

            /** process() on two upsamplers (two channels) at once; the same results. */
            static void processPair (Upsampler2x& p, double xp, double& p0, double& p1,
                                     Upsampler2x& q, double xq, double& q0, double& q1) noexcept;

        private:
            AllpassChain even, odd;
        };

        class Downsampler2x
        {
        public:
            void setCoefficients (const std::vector<double>& coefficients);
            void reset() noexcept;

            /** Two input samples in, one output sample out. */
            double process (double in0, double in1) noexcept;

            /** process() on two downsamplers at once: returns p's output, q's in qOut. */
            static double processPair (Downsampler2x& p, double p0, double p1,
                                       Downsampler2x& q, double q0, double q1, double& qOut) noexcept;

        private:
            AllpassChain even, odd;
        };
    } // namespace halfband

    /** Four-times oversampling of one channel in two half-band stages: a steep first stage
        (passband to 0.42 of the sample rate, so about 18.5 kHz at 44.1 kHz and 20 kHz at
        48 kHz, with the up and down pair about 6 dB down at Nyquist; more than 100 dB of
        image and alias rejection) and a cheaper second one, whose passband only has to
        reach that at four times the rate. Colour runs the dry path through it too, so the
        two stay matched; at 22.05 and 32 kHz the top is audibly rolled off while Colour is on. setCoefficients happen in prepare(); processing is real-time safe. */
    class Oversampler4x
    {
    public:
        static constexpr int factor = 4;

        Oversampler4x();

        void reset() noexcept;

        /** One input sample to four at the higher rate. */
        void up (float x, std::array<double, 4>& out) noexcept;

        /** Four samples at the higher rate back to one. */
        float down (const std::array<double, 4>& in) noexcept;

        /** up() and down() for two oversamplers (two channels) at once, their filters
            interleaved: exactly what separate calls give. */
        static void upPair (Oversampler4x& p, float xp, std::array<double, 4>& outP,
                            Oversampler4x& q, float xq, std::array<double, 4>& outQ) noexcept;
        static void downPair (Oversampler4x& p, const std::array<double, 4>& inP, float& outP,
                              Oversampler4x& q, const std::array<double, 4>& inQ, float& outQ) noexcept;

    private:
        halfband::Upsampler2x up1, up2a;
        halfband::Downsampler2x down1, down2a;
        // The second stage runs on two samples of the first stage per input sample, so it
        // keeps its own state continuous across them: one instance processes both.
    };
} // namespace unfurl
