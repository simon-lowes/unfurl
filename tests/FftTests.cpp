#include "TestHelpers.h"

#include <unfurl/Fft.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>

using Catch::Matchers::WithinAbs;

TEST_CASE ("FFT round trip restores the input", "[fft]")
{
    for (std::size_t n : { 32u, 256u, 1024u, 4096u })
    {
        unfurl::Fft fft (n);
        const auto x = testing::whiteNoise (n, 7);
        std::vector<float> spectrum (n + 2), back (n);

        fft.forward (x.data(), spectrum.data());
        fft.inverse (spectrum.data(), back.data());

        for (std::size_t i = 0; i < n; ++i)
            REQUIRE_THAT (back[i], WithinAbs (x[i], 1.0e-5));
    }
}

TEST_CASE ("FFT puts a sine in its bin with the expected magnitude", "[fft]")
{
    const std::size_t n = 1024;
    const std::size_t bin = 37;
    unfurl::Fft fft (n);

    std::vector<float> x (n), spectrum (n + 2);
    for (std::size_t i = 0; i < n; ++i)
        x[i] = static_cast<float> (std::cos (2.0 * testing::pi * static_cast<double> (bin * i) / static_cast<double> (n)));

    fft.forward (x.data(), spectrum.data());

    for (std::size_t k = 0; k <= n / 2; ++k)
    {
        const auto mag = std::hypot (spectrum[2 * k], spectrum[2 * k + 1]);
        REQUIRE_THAT (mag, WithinAbs (k == bin ? static_cast<float> (n) / 2.0f : 0.0f, 1.0e-2));
    }
}

TEST_CASE ("FFT DC and Nyquist bins are real", "[fft]")
{
    const std::size_t n = 64;
    unfurl::Fft fft (n);
    std::vector<float> x (n), spectrum (n + 2);

    for (std::size_t i = 0; i < n; ++i)
        x[i] = 1.0f + ((i % 2) == 0 ? 0.5f : -0.5f);

    fft.forward (x.data(), spectrum.data());

    REQUIRE_THAT (spectrum[0], WithinAbs (64.0, 1.0e-4));
    REQUIRE_THAT (spectrum[1], WithinAbs (0.0, 1.0e-6));
    REQUIRE_THAT (spectrum[n], WithinAbs (32.0, 1.0e-4));
    REQUIRE_THAT (spectrum[n + 1], WithinAbs (0.0, 1.0e-6));
}

TEST_CASE ("FFT does not allocate while transforming", "[fft][realtime]")
{
    unfurl::Fft fft (2048);
    std::vector<float> x (2048, 0.25f), spectrum (2050), back (2048);

    testing::AllocationCounter counter;
    fft.forward (x.data(), spectrum.data());
    fft.inverse (spectrum.data(), back.data());
    REQUIRE (counter.count() == 0);
}

TEST_CASE ("FFT refuses sizes it cannot do", "[fft]")
{
    REQUIRE_FALSE (unfurl::Fft::isValidSize (16));
    REQUIRE_FALSE (unfurl::Fft::isValidSize (1000));
    REQUIRE (unfurl::Fft::isValidSize (8192));
    REQUIRE_THROWS (unfurl::Fft (100));
}
