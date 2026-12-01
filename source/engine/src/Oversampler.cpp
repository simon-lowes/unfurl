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
