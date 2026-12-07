#include <unfurl/FilterBank.h>

#include <unfurl/Decibels.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

#if ! (defined (__GNUC__) || defined (__clang__)) && (defined (_M_X64) || defined (_M_AMD64))
 #include <emmintrin.h>
#endif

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

        /*  Two doubles worked on as one: one channel in each lane. Every operation is the
            IEEE operation the scalar code does, lane by lane, and expressions are written
            exactly as Biquad::process() writes them, so a compiler that fuses a multiply and
            add (fp-contract) fuses the same ones in both. GCC and Clang get vector
            extensions; MSVC on x64 gets SSE2 (it doesn't fuse by default); anything else
            gets two plain doubles. */
#if defined (__GNUC__) || defined (__clang__)
        using Pair = double __attribute__ ((vector_size (16)));
        using FloatPair = float __attribute__ ((vector_size (8)));

        inline Pair makePair (double a, double b) noexcept { return Pair { a, b }; }
        inline Pair fromFloats (float a, float b) noexcept { return __builtin_convertvector ((FloatPair { a, b }), Pair); }
        inline FloatPair toFloats (Pair p) noexcept { return __builtin_convertvector (p, FloatPair); }
        inline Pair throughFloat (Pair p) noexcept { return __builtin_convertvector (toFloats (p), Pair); }
        inline float lane0 (FloatPair p) noexcept { return p[0]; }
        inline float lane1 (FloatPair p) noexcept { return p[1]; }
        inline double low (Pair p) noexcept { return p[0]; }
        inline double high (Pair p) noexcept { return p[1]; }
        /** { x, a's low lane } and { a's high lane, b's low lane }. */
        inline Pair shiftIn (double x, Pair a) noexcept { return Pair { x, a[0] }; }
        inline Pair crossed (Pair a, Pair b) noexcept { return Pair { a[1], b[0] }; }
#elif defined (_M_X64) || defined (_M_AMD64)
        struct Pair
        {
            __m128d v;
        };
        struct FloatPair
        {
            __m128 v;
        };

        inline Pair operator* (Pair a, Pair b) noexcept { return { _mm_mul_pd (a.v, b.v) }; }
        inline Pair operator+ (Pair a, Pair b) noexcept { return { _mm_add_pd (a.v, b.v) }; }
        inline Pair operator- (Pair a, Pair b) noexcept { return { _mm_sub_pd (a.v, b.v) }; }
        inline Pair makePair (double a, double b) noexcept { return { _mm_set_pd (b, a) }; }
        inline Pair fromFloats (float a, float b) noexcept { return { _mm_cvtps_pd (_mm_set_ps (0.0f, 0.0f, b, a)) }; }
        inline FloatPair toFloats (Pair p) noexcept { return { _mm_cvtpd_ps (p.v) }; }
        inline Pair throughFloat (Pair p) noexcept { return { _mm_cvtps_pd (_mm_cvtpd_ps (p.v)) }; }
        inline float lane0 (FloatPair p) noexcept { return _mm_cvtss_f32 (p.v); }
        inline float lane1 (FloatPair p) noexcept { return _mm_cvtss_f32 (_mm_shuffle_ps (p.v, p.v, 1)); }
        inline double low (Pair p) noexcept { return _mm_cvtsd_f64 (p.v); }
        inline double high (Pair p) noexcept { return _mm_cvtsd_f64 (_mm_unpackhi_pd (p.v, p.v)); }
        inline Pair shiftIn (double x, Pair a) noexcept { return { _mm_unpacklo_pd (_mm_set_sd (x), a.v) }; }
        inline Pair crossed (Pair a, Pair b) noexcept { return { _mm_shuffle_pd (a.v, b.v, 1) }; }
#else
        struct Pair
        {
            double a, b;
        };
        struct FloatPair
        {
            float a, b;
        };

        inline Pair operator* (Pair x, Pair y) noexcept { return { x.a * y.a, x.b * y.b }; }
        inline Pair operator+ (Pair x, Pair y) noexcept { return { x.a + y.a, x.b + y.b }; }
        inline Pair operator- (Pair x, Pair y) noexcept { return { x.a - y.a, x.b - y.b }; }
        inline Pair makePair (double a, double b) noexcept { return { a, b }; }
        inline Pair fromFloats (float a, float b) noexcept { return { a, b }; }
        inline FloatPair toFloats (Pair p) noexcept { return { static_cast<float> (p.a), static_cast<float> (p.b) }; }
        inline Pair throughFloat (Pair p) noexcept { return { static_cast<float> (p.a), static_cast<float> (p.b) }; }
        inline float lane0 (FloatPair p) noexcept { return p.a; }
        inline float lane1 (FloatPair p) noexcept { return p.b; }
        inline double low (Pair p) noexcept { return p.a; }
        inline double high (Pair p) noexcept { return p.b; }
        inline Pair shiftIn (double x, Pair a) noexcept { return { x, a.a }; }
        inline Pair crossed (Pair a, Pair b) noexcept { return { a.b, b.a }; }
#endif

        /** Two biquads, one per lane, doing exactly what Biquad::process() does in each. */
        struct BiquadPair
        {
            Pair b0, b1, b2, a1, a2, s1, s2;

            BiquadPair (const Biquad& f, const Biquad& g) noexcept
            {
                const auto& c = f.coefficients();
                const auto& d = g.coefficients();
                b0 = makePair (c.b0, d.b0);
                b1 = makePair (c.b1, d.b1);
                b2 = makePair (c.b2, d.b2);
                a1 = makePair (c.a1, d.a1);
                a2 = makePair (c.a2, d.a2);
                const auto fs = f.state(), gs = g.state();
                s1 = makePair (fs.s1, gs.s1);
                s2 = makePair (fs.s2, gs.s2);
            }

            void storeTo (Biquad& f, Biquad& g) const noexcept
            {
                f.setState ({ lane (s1, 0), lane (s2, 0) });
                g.setState ({ lane (s1, 1), lane (s2, 1) });
            }

            /** In and out are float values held as doubles, as Biquad::process() takes and
                returns floats; the output is rounded to float on the way out. */
            Pair process (Pair in) noexcept
            {
                const auto y = b0 * in + s1;
                s1 = b1 * in - a1 * y + s2;
                s2 = b2 * in - a2 * y;
                return throughFloat (y);
            }

            static double lane (Pair p, int i) noexcept
            {
                double d[2];
                std::memcpy (d, &p, sizeof (d));
                return d[i];
            }
        };

        inline void write (float* x, float* y, std::size_t t, Pair p) noexcept
        {
            const auto f = toFloats (p);
            x[t] = lane0 (f);
            y[t] = lane1 (f);
        }

        /** Four filters in series over n >= 3 samples, run as a wavefront: filter k works on
            sample t - k while filter 0 takes sample t, so the four recursions are independent
            at each step and run two to a pair: filters 0 and 1 in one, 2 and 3 in the other.
            Every filter sees the same inputs in the same order and does the same arithmetic
            as four whole passes, so the output is the same to the bit. */
        void cascadeFour (Biquad* f, float* x, std::size_t n) noexcept
        {
            // The wavefront fills (three steps) and drains (three) one filter at a time.
            auto o0 = f[0].process (x[0]);
            auto o1 = f[1].process (o0);
            o0 = f[0].process (x[1]);
            auto o2 = f[2].process (o1);
            o1 = f[1].process (o0);
            o0 = f[0].process (x[2]);

            if (n > 3)
            {
                BiquadPair front (f[0], f[1]), back (f[2], f[3]);
                auto a = makePair (o0, o1);   // filters 0 and 1's latest outputs
                auto b = makePair (o2, 0.0);  // filter 2's latest output (and 3's)

                for (std::size_t t = 3; t < n; ++t)
                {
                    const auto nextBack = back.process (crossed (a, b));     // filters 2, 3 on 1's and 2's outputs
                    a = front.process (shiftIn (static_cast<double> (x[t]), a));  // filters 0, 1 on x[t] and 0's output
                    b = nextBack;
                    x[t - 3] = static_cast<float> (high (b));
                }

                front.storeTo (f[0], f[1]);
                back.storeTo (f[2], f[3]);
                o0 = static_cast<float> (low (a));
                o1 = static_cast<float> (high (a));
                o2 = static_cast<float> (low (b));
            }

            x[n - 3] = f[3].process (o2);
            o2 = f[2].process (o1);
            o1 = f[1].process (o0);
            x[n - 2] = f[3].process (o2);
            o2 = f[2].process (o1);
            x[n - 1] = f[3].process (o2);
        }

        /** cascadeFour() for two channels side by side, one in each lane of a pair (eight
            recursions in flight, four instructions' worth). */
        void cascadeFourInStep (Biquad* f, float* x, Biquad* g, float* y, std::size_t n) noexcept
        {
            BiquadPair q0 (f[0], g[0]), q1 (f[1], g[1]), q2 (f[2], g[2]), q3 (f[3], g[3]);

            auto o0 = q0.process (fromFloats (x[0], y[0]));
            auto o1 = q1.process (o0);
            o0 = q0.process (fromFloats (x[1], y[1]));
            auto o2 = q2.process (o1);
            o1 = q1.process (o0);
            o0 = q0.process (fromFloats (x[2], y[2]));

            for (std::size_t t = 3; t < n; ++t)
            {
                write (x, y, t - 3, q3.process (o2));
                o2 = q2.process (o1);
                o1 = q1.process (o0);
                o0 = q0.process (fromFloats (x[t], y[t]));
            }

            write (x, y, n - 3, q3.process (o2));
            o2 = q2.process (o1);
            o1 = q1.process (o0);
            write (x, y, n - 2, q3.process (o2));
            o2 = q2.process (o1);
            write (x, y, n - 1, q3.process (o2));

            q0.storeTo (f[0], g[0]);
            q1.storeTo (f[1], g[1]);
            q2.storeTo (f[2], g[2]);
            q3.storeTo (f[3], g[3]);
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
            BiquadPair q (filters[j], otherFilters[j]);
            for (std::size_t i = 0; i < numSamples; ++i)
                write (data, otherData, i, q.process (fromFloats (data[i], otherData[i])));
            q.storeTo (filters[j], otherFilters[j]);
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
