#include <unfurl/SpectralProcessor.h>

#include <unfurl/Decibels.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace unfurl
{
    void SpectralProcessor::prepare (double sampleRate, std::size_t fftSize, const BandLayout::Config& bands)
    {
        if (! Fft::isValidSize (fftSize))
            throw std::invalid_argument ("SpectralProcessor needs a power-of-two FFT size");

        size = fftSize;
        hop = size / 4;
        fft = std::make_unique<Fft> (size);

        hann.resize (size);
        sqrtHann.resize (size);

        for (std::size_t i = 0; i < size; ++i)
        {
            const auto w = 0.5 - 0.5 * std::cos (2.0 * pi * static_cast<double> (i) / static_cast<double> (size));
            hann[i] = static_cast<float> (w);
            sqrtHann[i] = static_cast<float> (std::sqrt (w));
        }

        for (auto& c : cores)
            c.prepare (sampleRate, size, bands, hann.data());

        raw.assign (size, 0.0f);
        rawKey.assign (size, 0.0f);
        windowed.assign (size, 0.0f);
        analysisSpectrum.assign (size + 2, 0.0f);
        logMagnitude.assign (size + 2, 0.0f);
        cepstrum.assign (size, 0.0f);

        for (std::size_t ch = 0; ch < maxChannels; ++ch)
        {
            inRing[ch].assign (size, 0.0f);
            keyRing[ch].assign (size, 0.0f);
            outRing[ch].assign (size, 0.0f);
            spectrum[ch].assign (size + 2, 0.0f);
            complexGains[ch].assign (size + 2, 0.0f);
        }

        reset();
    }

    void SpectralProcessor::reset() noexcept
    {
        for (auto& c : cores)
            c.reset();

        for (std::size_t ch = 0; ch < maxChannels; ++ch)
        {
            std::fill (inRing[ch].begin(), inRing[ch].end(), 0.0f);
            std::fill (keyRing[ch].begin(), keyRing[ch].end(), 0.0f);
            std::fill (outRing[ch].begin(), outRing[ch].end(), 0.0f);
        }

        pos = 0;
        sinceHop = 0;
    }

    void SpectralProcessor::run (float* const* channels, const float* const* key, std::size_t numChannels, std::size_t numSamples) noexcept
    {
        numChannels = std::min (numChannels, maxChannels);

        for (std::size_t i = 0; i < numSamples; ++i)
        {
            // The output slot for the sample written now holds what was input size samples ago.
            for (std::size_t ch = 0; ch < numChannels; ++ch)
            {
                auto& in = inRing[ch];
                auto& out = outRing[ch];
                in[pos] = channels[ch][i];
                keyRing[ch][pos] = key != nullptr ? key[ch][i] : in[pos];
                channels[ch][i] = out[pos];
                out[pos] = 0.0f;
            }

            pos = (pos + 1 == size) ? 0 : pos + 1;

            if (++sinceHop == hop)
            {
                sinceHop = 0;
                processFrame (numChannels);
            }
        }
    }

    void SpectralProcessor::processFrame (std::size_t numChannels) noexcept
    {
        const auto groups = numGroups (numChannels);

        for (std::size_t g = 0; g < groups; ++g)
            cores[g].beginFrame();

        const auto analysisWeight = linked ? 1.0f / static_cast<float> (numChannels) : 1.0f;

        for (std::size_t ch = 0; ch < numChannels; ++ch)
        {
            // Unwrap the rings: the oldest sample is at pos. The analysis hears the key ring
            // (the input itself without a key), over the same stretch as the audio shaped.
            const auto unwrap = [this] (const std::vector<float>& ring, std::vector<float>& into)
            {
                const auto first = size - pos;
                std::copy (ring.begin() + static_cast<std::ptrdiff_t> (pos), ring.end(), into.begin());
                std::copy (ring.begin(), ring.begin() + static_cast<std::ptrdiff_t> (pos), into.begin() + static_cast<std::ptrdiff_t> (first));
            };

            unwrap (inRing[ch], raw);
            unwrap (keyRing[ch], rawKey);

            for (std::size_t i = 0; i < size; ++i)
                windowed[i] = rawKey[i] * hann[i];

            fft->forward (windowed.data(), analysisSpectrum.data());
            coreFor (ch).addSpectrum (analysisSpectrum.data(), analysisWeight);

            for (std::size_t i = 0; i < size; ++i)
                windowed[i] = raw[i] * sqrtHann[i];

            fft->forward (windowed.data(), spectrum[ch].data());
        }

        for (std::size_t g = 0; g < groups; ++g)
        {
            cores[g].update();

            if (minimumPhase)
                makeMinimumPhase (cores[g].binGainsInDb(), complexGains[g]);
        }

        // Square-root Hann twice is Hann, which overlap-adds to 2 at this hop.
        constexpr float overlapGain = 0.5f;

        for (std::size_t ch = 0; ch < numChannels; ++ch)
        {
            auto& s = spectrum[ch];

            if (minimumPhase)
            {
                const auto& g = complexGains[linked ? 0 : ch];

                for (std::size_t k = 0; k <= size / 2; ++k)
                {
                    const auto re = s[2 * k], im = s[2 * k + 1];
                    s[2 * k] = re * g[2 * k] - im * g[2 * k + 1];
                    s[2 * k + 1] = re * g[2 * k + 1] + im * g[2 * k];
                }
            }
            else
            {
                const auto& gains = coreFor (ch).binGains();

                for (std::size_t k = 0; k < gains.size(); ++k)
                {
                    s[2 * k] *= gains[k];
                    s[2 * k + 1] *= gains[k];
                }
            }

            fft->inverse (s.data(), windowed.data());

            auto& out = outRing[ch];
            for (std::size_t i = 0; i < size; ++i)
            {
                auto j = pos + i;
                if (j >= size)
                    j -= size;
                out[j] += windowed[i] * sqrtHann[i] * overlapGain;
            }
        }

        ++frameCount;
    }

    void SpectralProcessor::makeMinimumPhase (const std::vector<float>& gainsDb, std::vector<float>& out) noexcept
    {
        // The real cepstrum of the log magnitude, folded onto positive quefrencies, is the
        // log spectrum of the minimum-phase filter with that magnitude (Oppenheim and Schafer,
        // "Discrete-Time Signal Processing", the homomorphic method).
        constexpr float dbToNeper = 0.11512925464970229f; // ln (10) / 20
        const auto bins = size / 2 + 1;

        for (std::size_t k = 0; k < bins; ++k)
        {
            logMagnitude[2 * k] = gainsDb[k] * dbToNeper;
            logMagnitude[2 * k + 1] = 0.0f;
        }

        fft->inverse (logMagnitude.data(), cepstrum.data());

        for (std::size_t n = 1; n < size / 2; ++n)
            cepstrum[n] *= 2.0f;
        std::fill (cepstrum.begin() + static_cast<std::ptrdiff_t> (size / 2 + 1), cepstrum.end(), 0.0f);

        fft->forward (cepstrum.data(), logMagnitude.data());

        for (std::size_t k = 0; k < bins; ++k)
        {
            const auto magnitude = std::exp (logMagnitude[2 * k]);
            const auto phase = logMagnitude[2 * k + 1];
            out[2 * k] = magnitude * std::cos (phase);
            out[2 * k + 1] = magnitude * std::sin (phase);
        }
    }
} // namespace unfurl
