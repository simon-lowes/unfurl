#include <unfurl/ToneShaper.h>

#include <unfurl/Decibels.h>

#include <algorithm>
#include <cmath>

namespace unfurl
{
    std::size_t ToneShaper::fftSizeFor (Quality quality, double sampleRate) noexcept
    {
        // The nearest power-of-two multiple of 48 kHz keeps the bins about 23 Hz wide.
        const auto octaves = std::round (std::log2 (std::max (sampleRate, 8000.0) / 48000.0));
        const auto scale = std::pow (2.0, std::clamp (octaves, -2.0, 3.0));
        const auto normalSize = static_cast<std::size_t> (2048.0 * scale);
        return quality == Quality::high ? normalSize * 2 : normalSize;
    }

    void ToneShaper::prepare (double sampleRate, int maximumBlockSize, int)
    {
        rate = sampleRate;
        maxBlock = std::max (1, maximumBlockSize);

        lowLatency.prepare (sampleRate, fftSizeFor (Quality::normal, sampleRate));
        normal.prepare (sampleRate, fftSizeFor (Quality::normal, sampleRate));
        high.prepare (sampleRate, fftSizeFor (Quality::high, sampleRate));

        for (std::size_t ch = 0; ch < maxChannels; ++ch)
        {
            dryDelay[ch].prepare (high.latency());
            dry[ch].assign (static_cast<std::size_t> (maxBlock), 0.0f);
        }

        colour.prepare (sampleRate);
        mix.prepare (sampleRate, 0.05);
        output.prepare (sampleRate, 0.05);
        setParameters (params);
        reset();
    }

    void ToneShaper::reset() noexcept
    {
        lowLatency.reset();
        normal.reset();
        high.reset();

        for (auto& d : dryDelay)
            d.reset();

        colour.reset();
        mix.snap (params.mix);
        output.snap (dbToGain (params.outputDb));
    }

    ApplyPath& ToneShaper::pathFor (Quality q) noexcept
    {
        switch (q)
        {
            case Quality::lowLatency: return lowLatency;
            case Quality::high:       return high;
            case Quality::normal:     break;
        }

        return normal;
    }

    void ToneShaper::setParameters (const ToneShaperParameters& p) noexcept
    {
        params = p;

        auto* wanted = &pathFor (p.quality);
        if (wanted != active)
        {
            wanted->reset();
            active = wanted;
        }

        const auto times = analysisTimes (p.speed, p.speedFine);

        for (auto* sp : { static_cast<ApplyPath*> (&lowLatency), static_cast<ApplyPath*> (&normal), static_cast<ApplyPath*> (&high) })
        {
            sp->setTimes (times);
            sp->setAmount (std::clamp (p.amount, 0.0f, 1.0f));
            sp->setHandles (p.handles);
            sp->setSquash (p.squashDb, p.squashCharacter);
        }

        for (auto& d : dryDelay)
            d.setDelay (active->latency());

        colour.setAmount (p.colour);
        mix.setTarget (std::clamp (p.mix, 0.0f, 1.0f));
        output.setTarget (dbToGain (p.outputDb));
    }

    int ToneShaper::latencySamples() const noexcept
    {
        return static_cast<int> (active->latency());
    }

    void ToneShaper::process (float* const* channels, int numChannels, int numSamples) noexcept
    {
        const auto chans = std::min (static_cast<std::size_t> (std::max (numChannels, 0)), maxChannels);
        auto done = 0;

        while (done < numSamples)
        {
            const auto n = std::min (numSamples - done, maxBlock);
            float* block[maxChannels] {};

            for (std::size_t ch = 0; ch < chans; ++ch)
            {
                block[ch] = channels[ch] + done;
                auto& d = dry[ch];
                for (int i = 0; i < n; ++i)
                    d[static_cast<std::size_t> (i)] = dryDelay[ch].process (block[ch][i]);
            }

            active->process (block, chans, static_cast<std::size_t> (n));

            float* dryBlock[maxChannels] {};
            for (std::size_t ch = 0; ch < chans; ++ch)
                dryBlock[ch] = dry[ch].data();

            colour.process (block, dryBlock, chans, static_cast<std::size_t> (n));

            for (int i = 0; i < n; ++i)
            {
                const auto m = mix.next();
                const auto g = output.next();

                for (std::size_t ch = 0; ch < chans; ++ch)
                {
                    const auto wet = block[ch][i];
                    const auto d = dry[ch][static_cast<std::size_t> (i)];
                    block[ch][i] = (d + m * (wet - d)) * g;
                }
            }

            done += n;
        }
    }
} // namespace unfurl
