#include <unfurl/LowLatencyProcessor.h>

#include <unfurl/Decibels.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace unfurl
{
    void LowLatencyProcessor::prepare (double sampleRate, std::size_t fftSize, const BandLayout::Config& bands)
    {
        if (! Fft::isValidSize (fftSize))
            throw std::invalid_argument ("LowLatencyProcessor needs a power-of-two FFT size");

        size = fftSize;
        mask = size - 1;
        hop = size / 4;
        fft = std::make_unique<Fft> (size);

        hann.resize (size);
        for (std::size_t i = 0; i < size; ++i)
            hann[i] = static_cast<float> (0.5 - 0.5 * std::cos (2.0 * pi * static_cast<double> (i) / static_cast<double> (size)));

        for (auto& c : cores)
        {
            c.prepare (sampleRate, size, bands, hann.data());
            c.setBinGainsWanted (false);   // the filters take band gains, never bin gains
        }

        design.prepare (sampleRate, cores[0].layout());

        for (auto& b : banks)
            b.prepare (design, static_cast<int> (hop));

        frame.assign (size, 0.0f);
        spectrum.assign (size + 2, 0.0f);
        filterGains.assign (design.numFilters(), 0.0f);

        for (auto& r : ring)
            r.assign (size, 0.0f);

        reset();
    }

    void LowLatencyProcessor::reset() noexcept
    {
        for (auto& c : cores)
            c.reset();
        for (auto& b : banks)
            b.reset();
        for (auto& r : ring)
            std::fill (r.begin(), r.end(), 0.0f);

        pos = 0;
        sinceHop = 0;
    }

    void LowLatencyProcessor::run (float* const* channels, const float* const* key, std::size_t numChannels, std::size_t numSamples) noexcept
    {
        numChannels = std::min (numChannels, maxChannels);
        std::size_t done = 0;

        while (done < numSamples)
        {
            // Up to the next frame: feed the analysis ring (the key when there is one), then
            // filter that stretch.
            const auto n = std::min (numSamples - done, hop - sinceHop);

            for (std::size_t ch = 0; ch < numChannels; ++ch)
            {
                auto& r = ring[ch];
                const auto* heard = key != nullptr ? key[ch] : channels[ch];
                for (std::size_t i = 0; i < n; ++i)
                    r[(pos + i) & mask] = heard[done + i];  // size is a power of two
            }

            // Linked channels glide through the same gains: a pair in step is filtered
            // together (the same output, the coefficients worked out once).
            for (std::size_t ch = 0; ch < numChannels; ++ch)
            {
                if (ch + 1 < numChannels && banks[ch].inStepWith (banks[ch + 1]))
                {
                    banks[ch].processInStep (channels[ch] + done, banks[ch + 1], channels[ch + 1] + done, n);
                    ++ch;
                }
                else
                {
                    banks[ch].process (channels[ch] + done, n);
                }
            }

            pos = (pos + n) & mask;
            sinceHop += n;
            done += n;

            if (sinceHop == hop)
            {
                sinceHop = 0;
                analyseFrame (numChannels);
            }
        }
    }

    void LowLatencyProcessor::analyseFrame (std::size_t numChannels) noexcept
    {
        const auto groups = numGroups (numChannels);

        for (std::size_t g = 0; g < groups; ++g)
            cores[g].beginFrame();

        const auto weight = linked ? 1.0f / static_cast<float> (numChannels) : 1.0f;

        for (std::size_t ch = 0; ch < numChannels; ++ch)
        {
            const auto& r = ring[ch];
            for (std::size_t i = 0; i < size; ++i)
                frame[i] = r[(pos + i) & mask] * hann[i];

            fft->forward (frame.data(), spectrum.data());
            coreFor (ch).addSpectrum (spectrum.data(), weight);
        }

        for (std::size_t g = 0; g < groups; ++g)
        {
            cores[g].update();
            design.solve (cores[g].bandGainsDb().data(), filterGains.data());

            for (std::size_t ch = 0; ch < numChannels; ++ch)
                if (linked || ch == g)
                    banks[ch].setTargets (filterGains.data());
        }

        ++frameCount;
    }
} // namespace unfurl
