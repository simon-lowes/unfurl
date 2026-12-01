#pragma once

#include <unfurl/BandLayout.h>
#include <unfurl/Biquad.h>
#include <unfurl/Realtime.h>

#include <complex>
#include <vector>

namespace unfurl
{
    /** The low-latency apply path's filters: one minimum-phase biquad per band (a low shelf
        at the first band, a high shelf at the last, peaking filters between), in series.

        Neighbouring filters overlap, so their gains aren't simply the band gains: setTargets()
        solves for filter gains whose combined response hits the band gains at the band
        centres (a precomputed inverse of how each filter's gain shows at every centre, then
        two refinements against the exact response). Gains glide to their new values over a
        hop and coefficients are recomputed every 16 samples, so changes never click.

        Design and matrices are made in prepare(); everything else is real-time safe. */
    class FilterBankDesign
    {
    public:
        static constexpr double bandwidthInSpacings = 1.8;

        void prepare (double sampleRate, const BandLayout& layout);

        std::size_t numFilters() const noexcept { return freqs.size(); }

        /** Filter gains (dB) whose cascade best gives the band gains at the band centres. */
        void solve (const float* bandGainsDb, float* filterGainsDb) const noexcept;

        Biquad::Coefficients coefficients (std::size_t filter, float gainDb) const noexcept;

        /** The cascade's response in dB at band centre i for the given filter gains. */
        float responseAtCentre (std::size_t centre, const float* filterGainsDb) const noexcept;

        float responseAt (double hz, const float* filterGainsDb) const noexcept;

    private:
        double rate = 48000.0;
        std::vector<double> freqs, qs, cosW, alpha;
        std::vector<double> inverse;   // numFilters x numFilters, row-major
        std::vector<std::complex<double>> z1, z2;   // e^{-jw}, e^{-2jw} at each centre
        mutable std::vector<float> scratch, correction;
    };

    class FilterBankChannel
    {
    public:
        void prepare (const FilterBankDesign& design, int glideSamples);
        void reset() noexcept;

        /** New filter gains to glide to (from FilterBankDesign::solve). */
        void setTargets (const float* filterGainsDb) noexcept;

        void process (float* data, std::size_t numSamples) noexcept UNFURL_NONBLOCKING;

        const std::vector<float>& currentGains() const noexcept { return current; }

        static constexpr int updateInterval = 16;

    private:
        void updateCoefficients() noexcept;

        const FilterBankDesign* design = nullptr;
        std::vector<Biquad> filters;
        std::vector<float> current, target, step;
        int glide = 512, glideLeft = 0, untilUpdate = 0;
        bool idle = true;
    };
} // namespace unfurl
