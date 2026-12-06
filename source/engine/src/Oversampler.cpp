#include <unfurl/Oversampler.h>

#include <unfurl/Decibels.h>

#include <cmath>
#include <stdexcept>

namespace unfurl
{
    namespace halfband
    {
        namespace
        {
            double integerPower (double x, int n) noexcept
            {
                double r = 1.0;
                for (int i = 0; i < n; ++i)
                    r *= x;
                return r;
            }

            // The elliptic modulus k and nome q for a transition band.
            void transitionParameters (double transition, double& k, double& q)
            {
                k = std::tan ((1.0 - transition * 2.0) * pi / 4.0);
                k *= k;
                const auto kk = std::pow (1.0 - k * k, 0.25);
                const auto e = 0.5 * (1.0 - kk) / (1.0 + kk);
                const auto e4 = e * e * e * e;
                // q = e + 2 e^5 + 15 e^9 + 150 e^13 (the nome's series).
                q = e * (1.0 + e4 * (2.0 + e4 * (15.0 + 150.0 * e4)));
            }

            double numeratorSum (double q, int order, int c)
            {
                double acc = 0.0, term = 0.0;
                int i = 0, sign = 1;
                do
                {
                    term = integerPower (q, i * (i + 1)) * std::sin ((i * 2 + 1) * c * pi / order) * sign;
                    acc += term;
                    sign = -sign;
                    ++i;
                }
                while (std::abs (term) > 1.0e-100 && i < 1000);
                return acc;
            }

            double denominatorSum (double q, int order, int c)
            {
                double acc = 0.0, term = 0.0;
                int i = 1, sign = -1;
                do
                {
                    term = integerPower (q, i * i) * std::cos (i * 2 * c * pi / order) * sign;
                    acc += term;
                    sign = -sign;
                    ++i;
                }
                while (std::abs (term) > 1.0e-100 && i < 1000);
                return acc;
            }
        }

        std::vector<double> designCoefficients (int numCoefficients, double transition)
        {
            if (numCoefficients < 1 || transition <= 0.0 || transition >= 0.5)
                throw std::invalid_argument ("Half-band design needs at least one coefficient and a transition in (0, 0.5)");

            double k = 0.0, q = 0.0;
            transitionParameters (transition, k, q);

            const auto order = numCoefficients * 2 + 1;
            std::vector<double> coefficients (static_cast<std::size_t> (numCoefficients));

            for (int index = 0; index < numCoefficients; ++index)
            {
                const auto c = index + 1;
                const auto num = numeratorSum (q, order, c) * std::pow (q, 0.25);
                const auto den = denominatorSum (q, order, c) + 0.5;
                const auto ww = num / den;
                const auto wwsq = ww * ww;
                const auto x = std::sqrt ((1.0 - wwsq * k) * (1.0 - wwsq / k)) / (1.0 + wwsq);
                coefficients[static_cast<std::size_t> (index)] = (1.0 - x) / (1.0 + x);
            }

            return coefficients;
        }

        void AllpassChain::setCoefficients (const double* coefficients, std::size_t count)
        {
            a.assign (coefficients, coefficients + count);
            xState.assign (count, 0.0);
            yState.assign (count, 0.0);
        }

        void AllpassChain::reset() noexcept
        {
            std::fill (xState.begin(), xState.end(), 0.0);
            std::fill (yState.begin(), yState.end(), 0.0);
        }

        double AllpassChain::process (double x) noexcept
        {
            for (std::size_t i = 0; i < a.size(); ++i)
            {
                const auto y = a[i] * (x - yState[i]) + xState[i];
                xState[i] = x;
                yState[i] = y;
                x = y;
            }

            return x;
        }

        template <std::size_t N>
        void AllpassChain::processChains (const std::array<AllpassChain*, N>& chains, std::array<double, N>& x) noexcept
        {
            const auto n = chains[0]->a.size();
            bool same = true;
            for (const auto* c : chains)
                same = same && c->a.size() == n;

            if (! same)
            {
                for (std::size_t k = 0; k < N; ++k)
                    x[k] = chains[k]->process (x[k]);
                return;
            }

            // Independent chains in one loop: each section of each chain does exactly what
            // process() does, with the other chains' work in flight while it waits.
            std::array<const double*, N> a {};
            std::array<double*, N> xs {}, ys {};
            for (std::size_t k = 0; k < N; ++k)
            {
                a[k] = chains[k]->a.data();
                xs[k] = chains[k]->xState.data();
                ys[k] = chains[k]->yState.data();
            }

            for (std::size_t i = 0; i < n; ++i)
                for (std::size_t k = 0; k < N; ++k)
                {
                    const auto y = a[k][i] * (x[k] - ys[k][i]) + xs[k][i];
                    xs[k][i] = x[k];
                    ys[k][i] = y;
                    x[k] = y;
                }
        }

        template void AllpassChain::processChains<2> (const std::array<AllpassChain*, 2>&, std::array<double, 2>&) noexcept;
        template void AllpassChain::processChains<4> (const std::array<AllpassChain*, 4>&, std::array<double, 4>&) noexcept;

        namespace
        {
            void split (const std::vector<double>& c, std::vector<double>& evens, std::vector<double>& odds)
            {
                evens.clear();
                odds.clear();
                for (std::size_t i = 0; i < c.size(); ++i)
                    (i % 2 == 0 ? evens : odds).push_back (c[i]);
            }
        }

        void Upsampler2x::setCoefficients (const std::vector<double>& coefficients)
        {
            std::vector<double> e, o;
            split (coefficients, e, o);
            even.setCoefficients (e.data(), e.size());
            odd.setCoefficients (o.data(), o.size());
        }

        void Upsampler2x::reset() noexcept
        {
            even.reset();
            odd.reset();
        }

        void Upsampler2x::process (double x, double& out0, double& out1) noexcept
        {
            out0 = even.process (x);
            out1 = odd.process (x);
        }

        void Downsampler2x::setCoefficients (const std::vector<double>& coefficients)
        {
            std::vector<double> e, o;
            split (coefficients, e, o);
            even.setCoefficients (e.data(), e.size());
            odd.setCoefficients (o.data(), o.size());
        }

        void Downsampler2x::reset() noexcept
        {
            even.reset();
            odd.reset();
        }

        double Downsampler2x::process (double in0, double in1) noexcept
        {
            return 0.5 * (even.process (in1) + odd.process (in0));
        }
    } // namespace halfband

    Oversampler4x::Oversampler4x()
    {
        // First stage at twice the rate: passband to 0.21 of it (20.2 kHz at 48 kHz), 12
        // sections. Second stage at four times: passband to 0.13 of it, 6 sections.
        const auto first = halfband::designCoefficients (12, 0.04);
        const auto second = halfband::designCoefficients (6, 0.12);

        up1.setCoefficients (first);
        down1.setCoefficients (first);
        up2a.setCoefficients (second);
        down2a.setCoefficients (second);
    }

    void Oversampler4x::reset() noexcept
    {
        up1.reset();
        up2a.reset();
        down1.reset();
        down2a.reset();
    }

    void halfband::Upsampler2x::processPair (Upsampler2x& p, double xp, double& p0, double& p1,
                                             Upsampler2x& q, double xq, double& q0, double& q1) noexcept
    {
        std::array<double, 4> v { xp, xp, xq, xq };
        AllpassChain::processChains<4> ({ &p.even, &p.odd, &q.even, &q.odd }, v);
        p0 = v[0];
        p1 = v[1];
        q0 = v[2];
        q1 = v[3];
    }

    double halfband::Downsampler2x::processPair (Downsampler2x& p, double p0, double p1, Downsampler2x& q, double q0, double q1, double& qOut) noexcept
    {
        std::array<double, 4> v { p1, p0, q1, q0 };
        AllpassChain::processChains<4> ({ &p.even, &p.odd, &q.even, &q.odd }, v);
        qOut = 0.5 * (v[2] + v[3]);
        return 0.5 * (v[0] + v[1]);
    }

    void Oversampler4x::upPair (Oversampler4x& p, float xp, std::array<double, 4>& outP,
                                Oversampler4x& q, float xq, std::array<double, 4>& outQ) noexcept
    {
        double pa = 0.0, pb = 0.0, qa = 0.0, qb = 0.0;
        halfband::Upsampler2x::processPair (p.up1, xp, pa, pb, q.up1, xq, qa, qb);
        halfband::Upsampler2x::processPair (p.up2a, pa, outP[0], outP[1], q.up2a, qa, outQ[0], outQ[1]);
        halfband::Upsampler2x::processPair (p.up2a, pb, outP[2], outP[3], q.up2a, qb, outQ[2], outQ[3]);
    }

    void Oversampler4x::downPair (Oversampler4x& p, const std::array<double, 4>& inP, float& outP,
                                  Oversampler4x& q, const std::array<double, 4>& inQ, float& outQ) noexcept
    {
        double qa = 0.0, qb = 0.0, qOut = 0.0;
        const auto pa = halfband::Downsampler2x::processPair (p.down2a, inP[0], inP[1], q.down2a, inQ[0], inQ[1], qa);
        const auto pb = halfband::Downsampler2x::processPair (p.down2a, inP[2], inP[3], q.down2a, inQ[2], inQ[3], qb);
        outP = static_cast<float> (halfband::Downsampler2x::processPair (p.down1, pa, pb, q.down1, qa, qb, qOut));
        outQ = static_cast<float> (qOut);
    }

    void Oversampler4x::up (float x, std::array<double, 4>& out) noexcept
    {
        double a = 0.0, b = 0.0;
        up1.process (x, a, b);
        up2a.process (a, out[0], out[1]);
        up2a.process (b, out[2], out[3]);
    }

    float Oversampler4x::down (const std::array<double, 4>& in) noexcept
    {
        const auto a = down2a.process (in[0], in[1]);
        const auto b = down2a.process (in[2], in[3]);
        return static_cast<float> (down1.process (a, b));
    }
} // namespace unfurl
