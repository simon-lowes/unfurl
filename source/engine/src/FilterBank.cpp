#include <unfurl/FilterBank.h>

#include <unfurl/Decibels.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace unfurl
{
    namespace
    {
        /** Inverts a square matrix in place (Gauss-Jordan with partial pivoting). */
        bool invert (std::vector<double>& m, std::size_t n)
        {
            std::vector<double> inv (n * n, 0.0);
            for (std::size_t i = 0; i < n; ++i)
                inv[i * n + i] = 1.0;

            for (std::size_t col = 0; col < n; ++col)
            {
                auto pivot = col;
                for (std::size_t r = col + 1; r < n; ++r)
                    if (std::abs (m[r * n + col]) > std::abs (m[pivot * n + col]))
                        pivot = r;

                if (std::abs (m[pivot * n + col]) < 1.0e-12)
                    return false;

                if (pivot != col)
                    for (std::size_t k = 0; k < n; ++k)
                    {
                        std::swap (m[col * n + k], m[pivot * n + k]);
                        std::swap (inv[col * n + k], inv[pivot * n + k]);
                    }

                const auto d = m[col * n + col];
                for (std::size_t k = 0; k < n; ++k)
                {
                    m[col * n + k] /= d;
                    inv[col * n + k] /= d;
                }

                for (std::size_t r = 0; r < n; ++r)
                {
                    if (r == col)
                        continue;
                    const auto f = m[r * n + col];
                    if (f == 0.0)
                        continue;
                    for (std::size_t k = 0; k < n; ++k)
                    {
                        m[r * n + k] -= f * m[col * n + k];
                        inv[r * n + k] -= f * inv[col * n + k];
                    }
                }
            }

            m = std::move (inv);
            return true;
        }

        /** Four filters in series over n >= 3 samples, run as a wavefront: filter k works on
            sample t - k while filter 0 takes sample t, so four independent recursions are in
            flight instead of one. Every filter sees the same inputs in the same order and does
            the same arithmetic as four whole passes, so the output is the same to the bit. */
        void cascadeFour (Biquad* f, float* x, std::size_t n) noexcept
        {
            auto f0 = f[0], f1 = f[1], f2 = f[2], f3 = f[3];

            auto o0 = f0.process (x[0]);
            auto o1 = f1.process (o0);
            o0 = f0.process (x[1]);
            auto o2 = f2.process (o1);
            o1 = f1.process (o0);
            o0 = f0.process (x[2]);

            for (std::size_t t = 3; t < n; ++t)
            {
                x[t - 3] = f3.process (o2);
                o2 = f2.process (o1);
                o1 = f1.process (o0);
                o0 = f0.process (x[t]);
            }

            x[n - 3] = f3.process (o2);
            o2 = f2.process (o1);
            o1 = f1.process (o0);
            x[n - 2] = f3.process (o2);
            o2 = f2.process (o1);
            x[n - 1] = f3.process (o2);

            f[0] = f0;
            f[1] = f1;
            f[2] = f2;
            f[3] = f3;
        }

        /** cascadeFour() for two channels side by side (eight recursions in flight). */
        void cascadeFourInStep (Biquad* f, float* x, Biquad* g, float* y, std::size_t n) noexcept
        {
            auto f0 = f[0], f1 = f[1], f2 = f[2], f3 = f[3];
            auto g0 = g[0], g1 = g[1], g2 = g[2], g3 = g[3];

            auto o0 = f0.process (x[0]);
            auto p0 = g0.process (y[0]);
            auto o1 = f1.process (o0);
            auto p1 = g1.process (p0);
            o0 = f0.process (x[1]);
            p0 = g0.process (y[1]);
            auto o2 = f2.process (o1);
            auto p2 = g2.process (p1);
            o1 = f1.process (o0);
            p1 = g1.process (p0);
            o0 = f0.process (x[2]);
            p0 = g0.process (y[2]);

            for (std::size_t t = 3; t < n; ++t)
            {
                x[t - 3] = f3.process (o2);
                y[t - 3] = g3.process (p2);
                o2 = f2.process (o1);
                p2 = g2.process (p1);
                o1 = f1.process (o0);
                p1 = g1.process (p0);
                o0 = f0.process (x[t]);
                p0 = g0.process (y[t]);
            }

            x[n - 3] = f3.process (o2);
            y[n - 3] = g3.process (p2);
            o2 = f2.process (o1);
            p2 = g2.process (p1);
            o1 = f1.process (o0);
            p1 = g1.process (p0);
            x[n - 2] = f3.process (o2);
            y[n - 2] = g3.process (p2);
            o2 = f2.process (o1);
            p2 = g2.process (p1);
            x[n - 1] = f3.process (o2);
            y[n - 1] = g3.process (p2);

            f[0] = f0;
            f[1] = f1;
            f[2] = f2;
            f[3] = f3;
            g[0] = g0;
            g[1] = g1;
            g[2] = g2;
            g[3] = g3;
        }
    }

    void runCascade (Biquad* filters, std::size_t count, float* data, std::size_t numSamples) noexcept
    {
        std::size_t j = 0;

        if (numSamples >= 3)
            for (; j + 4 <= count; j += 4)
                cascadeFour (filters + j, data, numSamples);

        for (; j < count; ++j)
            filters[j].process (data, numSamples);
    }

    void runCascadeInStep (Biquad* filters, float* data, Biquad* otherFilters, float* otherData, std::size_t count, std::size_t numSamples) noexcept
    {
        std::size_t j = 0;

        if (numSamples >= 3)
            for (; j + 4 <= count; j += 4)
                cascadeFourInStep (filters + j, data, otherFilters + j, otherData, numSamples);

        for (; j < count; ++j)
        {
            auto& f = filters[j];
            auto& g = otherFilters[j];
            for (std::size_t i = 0; i < numSamples; ++i)
            {
                data[i] = f.process (data[i]);
                otherData[i] = g.process (otherData[i]);
            }
        }
    }

    void FilterBankDesign::prepare (double sampleRate, const BandLayout& layout)
    {
        rate = sampleRate;
        const auto n = layout.numBands();
        freqs.resize (n);
        qs.resize (n);
        cosW.resize (n);
        alpha.resize (n);
        z1.resize (n);
        z2.resize (n);
        scratch.assign (n, 0.0f);
        correction.assign (n, 0.0f);
        cascade.assign (n, Biquad::Coefficients {});

        for (std::size_t b = 0; b < n; ++b)
        {
            freqs[b] = layout.centreHz (b);
            // A bandwidth of nearly two band spacings, as a Q: wide enough that neighbours
            // blend without ripple between the centres.
            const auto spacing = 0.5 * (static_cast<double> (layout.upperEdgeHz (b)) - layout.lowerEdgeHz (b));
            qs[b] = std::clamp (freqs[b] / (bandwidthInSpacings * spacing), 0.3, 8.0);

            const auto w = 2.0 * pi * freqs[b] / sampleRate;
            cosW[b] = std::cos (w);
            alpha[b] = std::sin (w) / (2.0 * qs[b]);
            z1[b] = std::polar (1.0, -w);
            z2[b] = z1[b] * z1[b];
        }

        // The shelves' frequency terms, worked out as Biquad::lowShelf() and highShelf() would
        // (the same expressions), so coefficients() only has the gain left to do.
        const auto lowW = 2.0 * pi * (freqs[0] * 1.2) / sampleRate;
        const auto highW = 2.0 * pi * (freqs[n - 1] / 1.2) / sampleRate;
        lowShelfCos = std::cos (lowW);
        lowShelfSin = std::sin (lowW);
        highShelfCos = std::cos (highW);
        highShelfSin = std::sin (highW);

        // How 1 dB on each filter shows at every centre (filters are nearly linear in dB for
        // gains this size; the refinements in solve() take care of the rest).
        std::vector<double> m (n * n);
        for (std::size_t j = 0; j < n; ++j)
        {
            const auto c = coefficients (j, 1.0f);
            for (std::size_t i = 0; i < n; ++i)
                m[i * n + j] = c.magnitudeDb (freqs[i], sampleRate);
        }

        if (! invert (m, n))
            throw std::runtime_error ("Filter bank interaction matrix is singular");

        inverse = std::move (m);
    }

    Biquad::Coefficients FilterBankDesign::coefficients (std::size_t filter, float gainDb) const noexcept
    {
        const auto last = freqs.size() - 1;

        if (filter == 0)
            return Biquad::lowShelfAt (lowShelfCos, lowShelfSin, gainDb, 0.9);

        if (filter == last)
            return Biquad::highShelfAt (highShelfCos, highShelfSin, gainDb, 0.9);

        // Peaking, with the frequency terms precomputed: only A changes with the gain.
        const auto a = std::pow (10.0, gainDb / 40.0);
        const auto al = alpha[filter];
        const auto c = cosW[filter];
        const auto a0 = 1.0 + al / a;
        return { (1.0 + al * a) / a0, -2.0 * c / a0, (1.0 - al * a) / a0, -2.0 * c / a0, (1.0 - al / a) / a0 };
    }

    float FilterBankDesign::responseAtCentre (std::size_t centre, const float* filterGainsDb) const noexcept
    {
        std::complex<double> h (1.0, 0.0);
        const auto& e1 = z1[centre];
        const auto& e2 = z2[centre];

        for (std::size_t j = 0; j < freqs.size(); ++j)
        {
            if (filterGainsDb[j] == 0.0f)
                continue;
            const auto c = coefficients (j, filterGainsDb[j]);
            h *= (c.b0 + c.b1 * e1 + c.b2 * e2) / (1.0 + c.a1 * e1 + c.a2 * e2);
        }

        return static_cast<float> (20.0 * std::log10 (std::max (std::abs (h), 1.0e-12)));
    }

    float FilterBankDesign::responseAtCentre (std::size_t centre, const float* filterGainsDb, const Biquad::Coefficients* coefficientsFor) const noexcept
    {
        std::complex<double> h (1.0, 0.0);
        const auto& e1 = z1[centre];
        const auto& e2 = z2[centre];

        for (std::size_t j = 0; j < freqs.size(); ++j)
        {
            if (filterGainsDb[j] == 0.0f)
                continue;
            const auto& c = coefficientsFor[j];
            h *= (c.b0 + c.b1 * e1 + c.b2 * e2) / (1.0 + c.a1 * e1 + c.a2 * e2);
        }

        return static_cast<float> (20.0 * std::log10 (std::max (std::abs (h), 1.0e-12)));
    }

    float FilterBankDesign::responseAt (double hz, const float* filterGainsDb) const noexcept
    {
        double db = 0.0;
        for (std::size_t j = 0; j < freqs.size(); ++j)
            db += coefficients (j, filterGainsDb[j]).magnitudeDb (hz, rate);
        return static_cast<float> (db);
    }

    void FilterBankDesign::solve (const float* bandGainsDb, float* filterGainsDb) const noexcept
    {
        const auto n = freqs.size();

        const auto multiply = [&] (const float* v, float* out)
        {
            for (std::size_t i = 0; i < n; ++i)
            {
                double acc = 0.0;
                for (std::size_t j = 0; j < n; ++j)
                    acc += inverse[i * n + j] * v[j];
                out[i] = static_cast<float> (acc);
            }
        };

        multiply (bandGainsDb, filterGainsDb);

        for (int pass = 0; pass < 2; ++pass)
        {
            // Each filter's coefficients once per refinement, not once per centre: the same
            // values, n times fewer evaluations.
            for (std::size_t j = 0; j < n; ++j)
                if (filterGainsDb[j] != 0.0f)
                    cascade[j] = coefficients (j, filterGainsDb[j]);

            for (std::size_t i = 0; i < n; ++i)
                scratch[i] = bandGainsDb[i] - responseAtCentre (i, filterGainsDb, cascade.data());

            multiply (scratch.data(), correction.data());

            for (std::size_t i = 0; i < n; ++i)
                filterGainsDb[i] = std::clamp (filterGainsDb[i] + correction[i], -30.0f, 30.0f);
        }
    }

    void FilterBankChannel::prepare (const FilterBankDesign& d, int glideSamples)
    {
        design = &d;
        const auto n = d.numFilters();
        filters.assign (n, Biquad());
        current.assign (n, 0.0f);
        target.assign (n, 0.0f);
        step.assign (n, 0.0f);
        glide = std::max (updateInterval, glideSamples);
        reset();
    }

    void FilterBankChannel::reset() noexcept
    {
        for (auto& f : filters)
        {
            f.reset();
            f.setCoefficients ({});
        }

        std::fill (current.begin(), current.end(), 0.0f);
        std::fill (target.begin(), target.end(), 0.0f);
        std::fill (step.begin(), step.end(), 0.0f);
        glideLeft = 0;
        untilUpdate = 0;
        idle = true;
    }

    void FilterBankChannel::setTargets (const float* filterGainsDb) noexcept
    {
        const auto updates = static_cast<float> (glide / updateInterval);

        for (std::size_t j = 0; j < target.size(); ++j)
        {
            target[j] = filterGainsDb[j];
            step[j] = (target[j] - current[j]) / updates;

            // Until the first non-zero gain the filters are skipped (exactly transparent).
            if (target[j] != 0.0f)
                idle = false;
        }

        glideLeft = glide / updateInterval;
    }

    void FilterBankChannel::updateCoefficients() noexcept
    {
        if (glideLeft > 0)
        {
            --glideLeft;
            for (std::size_t j = 0; j < current.size(); ++j)
                current[j] = glideLeft == 0 ? target[j] : current[j] + step[j];
        }

        for (std::size_t j = 0; j < current.size(); ++j)
            filters[j].setCoefficients (current[j] == 0.0f ? Biquad::Coefficients {} : design->coefficients (j, current[j]));
    }

    void FilterBankChannel::process (float* data, std::size_t numSamples) noexcept
    {
        std::size_t done = 0;

        while (done < numSamples)
        {
            if (untilUpdate == 0)
            {
                if (glideLeft > 0)
                    updateCoefficients();
                untilUpdate = updateInterval;
            }

            const auto n = std::min (numSamples - done, static_cast<std::size_t> (untilUpdate));

            if (! idle)
                runCascade (filters.data(), filters.size(), data + done, n);

            done += n;
            untilUpdate -= static_cast<int> (n);
        }
    }

    bool FilterBankChannel::inStepWith (const FilterBankChannel& other) const noexcept
    {
        return design == other.design && glide == other.glide && glideLeft == other.glideLeft
            && untilUpdate == other.untilUpdate && idle == other.idle
            && current == other.current && target == other.target && step == other.step;
    }

    void FilterBankChannel::processInStep (float* data, FilterBankChannel& other, float* otherData, std::size_t numSamples) noexcept
    {
        std::size_t done = 0;

        while (done < numSamples)
        {
            if (untilUpdate == 0)
            {
                if (glideLeft > 0)
                {
                    updateCoefficients();

                    for (std::size_t j = 0; j < filters.size(); ++j)
                        other.filters[j].setCoefficients (filters[j].coefficients());
                }
                untilUpdate = updateInterval;
            }

            const auto n = std::min (numSamples - done, static_cast<std::size_t> (untilUpdate));

            if (! idle)
                runCascadeInStep (filters.data(), data + done, other.filters.data(), otherData + done, filters.size(), n);

            done += n;
            untilUpdate -= static_cast<int> (n);
        }

        // The other channel's state follows (its gains glided exactly as these did).
        std::copy (current.begin(), current.end(), other.current.begin());
        other.glideLeft = glideLeft;
        other.untilUpdate = untilUpdate;
    }
} // namespace unfurl
