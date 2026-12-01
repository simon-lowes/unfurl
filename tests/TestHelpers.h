#pragma once

#include <cmath>
#include <cstddef>
#include <random>
#include <vector>

namespace testing
{
    inline constexpr double pi = 3.14159265358979323846;

    /** Gaussian noise the same on every platform: std::mt19937's output is defined by the
        standard, but std::normal_distribution's is not, so Box-Muller is done here. */
    class Gaussian
    {
    public:
        explicit Gaussian (unsigned seed) : rng (seed) {}

        float operator() ()
        {
            if (hasSpare)
            {
                hasSpare = false;
                return spare;
            }

            const auto u1 = (static_cast<double> (rng()) + 1.0) / 4294967297.0;
            const auto u2 = static_cast<double> (rng()) / 4294967296.0;
            const auto r = std::sqrt (-2.0 * std::log (u1));
            spare = static_cast<float> (r * std::sin (2.0 * pi * u2));
            hasSpare = true;
            return static_cast<float> (r * std::cos (2.0 * pi * u2));
        }

    private:
        std::mt19937 rng;
        float spare = 0.0f;
        bool hasSpare = false;
    };

    inline std::vector<float> whiteNoise (std::size_t length, unsigned seed, float amplitude = 1.0f)
    {
        Gaussian gaussian (seed);
        std::vector<float> v (length);
        for (auto& s : v)
            s = gaussian() * amplitude;
        return v;
    }

    /** Pink noise (power falling 3 dB an octave) from Paul Kellett's published filter. */
    inline std::vector<float> pinkNoise (std::size_t length, unsigned seed, float amplitude = 1.0f)
    {
        const auto white = whiteNoise (length, seed);
        std::vector<float> v (length);
        double b0 = 0, b1 = 0, b2 = 0, b3 = 0, b4 = 0, b5 = 0, b6 = 0;

        for (std::size_t i = 0; i < length; ++i)
        {
            const double w = white[i];
            b0 = 0.99886 * b0 + w * 0.0555179;
            b1 = 0.99332 * b1 + w * 0.0750759;
            b2 = 0.96900 * b2 + w * 0.1538520;
            b3 = 0.86650 * b3 + w * 0.3104856;
            b4 = 0.55000 * b4 + w * 0.5329522;
            b5 = -0.7616 * b5 - w * 0.0168980;
            v[i] = static_cast<float> ((b0 + b1 + b2 + b3 + b4 + b5 + b6 + w * 0.5362) * 0.11 * amplitude);
            b6 = w * 0.115926;
        }

        return v;
    }

    inline std::vector<float> sine (std::size_t length, double frequency, double sampleRate, float amplitude = 1.0f)
    {
        std::vector<float> v (length);
        for (std::size_t i = 0; i < length; ++i)
            v[i] = amplitude * static_cast<float> (std::sin (2.0 * pi * frequency * static_cast<double> (i) / sampleRate));
        return v;
    }

    inline double rms (const float* data, std::size_t length)
    {
        double sum = 0.0;
        for (std::size_t i = 0; i < length; ++i)
            sum += static_cast<double> (data[i]) * data[i];
        return length > 0 ? std::sqrt (sum / static_cast<double> (length)) : 0.0;
    }

    inline double rms (const std::vector<float>& v) { return rms (v.data(), v.size()); }

    inline double toDb (double x) { return 20.0 * std::log10 (std::max (x, 1.0e-30)); }

    /** Counts allocations and frees made on this thread while it lives, so tests can show
        the audio path does neither (AllocationCounter.cpp replaces operator new and delete). */
    class AllocationCounter
    {
    public:
        AllocationCounter();
        ~AllocationCounter();

        AllocationCounter (const AllocationCounter&) = delete;
        AllocationCounter& operator= (const AllocationCounter&) = delete;

        std::size_t count() const;
    };
} // namespace testing
