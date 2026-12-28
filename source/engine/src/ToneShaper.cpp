#include <unfurl/ToneShaper.h>

#include <unfurl/Decibels.h>

#include <algorithm>
#include <cmath>

namespace unfurl
{
    namespace
    {
        constexpr double defaultSampleRate = 48000.0;
        constexpr double minSampleRate = 8000.0;
        constexpr double maxSampleRate = 768000.0;
        constexpr float maxSampleMagnitude = 1.0e6f; // +120 dBFS ceiling against hostile finite floats

        double sanitiseSampleRate (double sampleRate) noexcept
        {
            return (std::isfinite (sampleRate) && sampleRate >= minSampleRate && sampleRate <= maxSampleRate)
                       ? sampleRate
                       : defaultSampleRate;
        }

        float sanitiseSample (float x) noexcept
        {
            return std::isfinite (x) ? std::clamp (x, -maxSampleMagnitude, maxSampleMagnitude) : 0.0f;
        }
    } // namespace

    std::size_t ToneShaper::fftSizeFor (Quality quality, double sampleRate) noexcept
    {
        const auto safeRate = sanitiseSampleRate (sampleRate);
        // The nearest power-of-two multiple of 48 kHz keeps the bins about 23 Hz wide.
        const auto octaves = std::round (std::log2 (safeRate / 48000.0));
        const auto scale = std::pow (2.0, std::clamp (octaves, -2.0, 3.0));
        const auto normalSize = static_cast<std::size_t> (2048.0 * scale);
        return quality == Quality::high ? normalSize * 2 : normalSize;
    }

    int ToneShaper::latencyFor (Quality quality, double sampleRate) noexcept
    {
        return quality == Quality::lowLatency ? 0 : static_cast<int> (fftSizeFor (quality, sampleRate));
    }

    void ToneShaper::prepare (double sampleRate, int maximumBlockSize, int)
    {
        const auto safeRate = sanitiseSampleRate (sampleRate);
        rate = safeRate;
        maxBlock = std::max (1, maximumBlockSize);

        lowLatency.prepare (safeRate, fftSizeFor (Quality::normal, safeRate));
        normal.prepare (safeRate, fftSizeFor (Quality::normal, safeRate));
        high.prepare (safeRate, fftSizeFor (Quality::high, safeRate));

        for (std::size_t ch = 0; ch < maxChannels; ++ch)
        {
            dryDelay[ch].prepare (high.latency());
            passDelay[ch].prepare (high.latency());
            dry[ch].assign (static_cast<std::size_t> (maxBlock), 0.0f);
            keyCopy[ch].assign (static_cast<std::size_t> (maxBlock), 0.0f);

            for (auto* k : { &dryWeighting[ch], &wetWeighting[ch] })
            {
                k->shelf.setCoefficients (Biquad::highShelf (safeRate, 1500.0, 4.0));
                k->highPass.setCoefficients (Biquad::highPass (safeRate, 38.0, 0.5));
            }
        }

        capture.prepare (safeRate);
        captureMono.assign (static_cast<std::size_t> (maxBlock), 0.0f);
        wasCapturing = false;

        colour.prepare (safeRate);
        mix.prepare (safeRate, 0.05);
        output.prepare (safeRate, 0.05);
        deltaBlend.prepare (safeRate, 0.02);
        loudnessCoeff = std::exp (-1.0 / (3.0 * safeRate));
        autoGainCoeff = static_cast<float> (std::exp (-1.0 / (0.5 * safeRate)));
        switchStep = static_cast<float> (1.0 / (0.01 * safeRate));
        fresh = true;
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
        for (auto& d : passDelay)
            d.reset();
        for (auto* k : { &dryWeighting, &wetWeighting })
            for (auto& w : *k)
                w.reset();

        colour.reset();
        mix.snap (params.mix);
        output.snap (dbToGain (params.outputDb));
        deltaBlend.snap (params.delta ? 1.0f : 0.0f);
        dryLoudness = wetLoudness = 0.0;
        autoGainValue = 1.0f;

        applyStructure();
        switching = Switch::none;
        switchGain = 1.0f;
        holdLeft = 0;
        holdLonger = false;
        fresh = true;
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

    void ToneShaper::configurePaths() noexcept
    {
        // Linked analyses both channels together; every other mode keeps them apart (in the
        // single-channel modes only one channel goes through at all).
        const auto link = stereo == StereoMode::linked;
        lowLatency.setLinked (link);
        normal.setLinked (link);
        high.setLinked (link);
    }

    void ToneShaper::applyStructure() noexcept
    {
        auto* wanted = &pathFor (params.quality);
        const auto stereoChanged = params.stereo != stereo;

        if (stereoChanged)
        {
            stereo = params.stereo;
            configurePaths();
        }

        const auto cleanChanged = params.clean != activeClean;

        if (cleanChanged)
        {
            // Resets both paths; the active one is reset below in any case.
            normal.setClean (params.clean);
            high.setClean (params.clean);
            activeClean = params.clean;
        }

        if (wanted != active || stereoChanged || cleanChanged)
        {
            wanted->reset();
            for (auto& d : passDelay)
                d.reset();
            active = wanted;
        }

        activeQuality = params.quality;

        for (auto& d : dryDelay)
            d.setDelay (active->latency());
        for (auto& d : passDelay)
            d.setDelay (active->latency());
    }

    void ToneShaper::setParameters (const ToneShaperParameters& p) noexcept
    {
        params = p;

        // A new quality or stereo mode: at once if nothing is playing, otherwise process()
        // fades over to it.
        if (fresh)
            applyStructure();

        // Clean only changes the Normal and High paths: while Low latency plays they switch
        // at once, out of earshot.
        if (params.clean != activeClean && active == &lowLatency && params.quality == Quality::lowLatency)
        {
            normal.setClean (params.clean);
            high.setClean (params.clean);
            activeClean = params.clean;
        }

        const auto times = analysisTimes (p.speed, p.speedFine);

        for (auto* sp : { static_cast<ApplyPath*> (&lowLatency), static_cast<ApplyPath*> (&normal), static_cast<ApplyPath*> (&high) })
        {
            sp->setTimes (times);
            sp->setAmount (std::clamp (p.amount, 0.0f, 1.0f));
            sp->setProfile (p.profile);
            sp->setHandles (p.handles);
            sp->setSquash (p.squashDb, p.squashCharacter);
            sp->setFocus (p.focusLowHz, p.focusHighHz);
            sp->setSteadyLevel (p.steadyLevel);
            sp->setLongTermMatch (p.longTermMatch);
            sp->setFullReach (p.fullReach);
            sp->setPreciseMatch (p.preciseMatch);
            sp->setBandFit (p.bandFit);
            sp->setStereoLink (std::clamp (p.stereoLink, 0.0f, 1.0f));
        }

        normal.setMinimumPhase (p.phase == Phase::minimum);
        high.setMinimumPhase (p.phase == Phase::minimum);
        // Look-ahead changes only which frame's gains Normal and High apply (and so which ones
        // Long-term match measures each frame against): no reset, no fade, no change of
        // latency. Low latency applies its gains after the frame in any case.
        normal.setLookAhead (p.lookAhead);
        high.setLookAhead (p.lookAhead);

        colour.setAmount (p.colour);
        mix.setTarget (std::clamp (p.mix, 0.0f, 1.0f));
        output.setTarget (dbToGain (p.outputDb));
        deltaBlend.setTarget (p.delta ? 1.0f : 0.0f);
    }

    void ToneShaper::listen (const float* const* block, std::size_t chans, int n) noexcept
    {
        if (params.capturing && ! wasCapturing)
            capture.start();

        if (! params.capturing && wasCapturing)
        {
            // Finished: a curve from enough audio replaces the Captured profile's.
            if (const auto count = capture.finish (capturedPoints.data(), capturedPoints.size()); count > 0)
            {
                capturedCount = count;
                for (auto* path : { static_cast<ApplyPath*> (&lowLatency), static_cast<ApplyPath*> (&normal), static_cast<ApplyPath*> (&high) })
                    path->setCapturedBase (capturedPoints.data(), capturedCount);
                ++captureSerial;
            }
        }

        wasCapturing = params.capturing;

        if (! params.capturing || chans == 0 || n <= 0)
            return;

        downmixForCapture (block, chans, static_cast<std::size_t> (n), captureMono.data());
        capture.push (captureMono.data(), static_cast<std::size_t> (n));
    }

    void ToneShaper::setCapturedTarget (const TargetCurve::Point* points, std::size_t count) noexcept
    {
        capturedCount = std::min (count, capturedPoints.size());
        if (points != nullptr && capturedCount > 0)
            std::copy (points, points + capturedCount, capturedPoints.begin());
        else
            capturedCount = 0;

        for (auto* path : { static_cast<ApplyPath*> (&lowLatency), static_cast<ApplyPath*> (&normal), static_cast<ApplyPath*> (&high) })
            path->setCapturedBase (capturedPoints.data(), capturedCount);

        // A malformed curve is refused by the target (Universal instead); report what it took.
        if (! normal.core().targetCurve().hasCapturedBase())
            capturedCount = 0;
    }

    std::size_t ToneShaper::capturedTarget (TargetCurve::Point* points, std::size_t maxCount) const noexcept
    {
        const auto count = std::min (capturedCount, maxCount);
        std::copy (capturedPoints.begin(), capturedPoints.begin() + static_cast<std::ptrdiff_t> (count), points);
        return count;
    }

    void ToneShaper::prepareKey (const float* const* key, std::size_t keyChans, int offset, std::size_t chans, int n, float** into) noexcept
    {
        // Channel for channel; a mono key feeds both channels; a stereo key for a mono input
        // is averaged. Non-finite samples become silence, as the input's do.
        for (std::size_t ch = 0; ch < chans; ++ch)
        {
            auto* out = keyCopy[ch].data();
            into[ch] = out;

            for (int i = 0; i < n; ++i)
            {
                const auto j = offset + i;
                float x = 0.0f;
                if (keyChans >= chans)
                    x = (chans == 1 && keyChans == 2)
                            ? 0.5f * (sanitiseSample (key[0][j]) + sanitiseSample (key[1][j]))
                            : sanitiseSample (key[ch][j]);
                else
                    x = sanitiseSample (key[0][j]);
                out[i] = x;
            }
        }
    }

    void ToneShaper::encode (float* const* block, std::size_t chans, int n) noexcept
    {
        if (chans < 2 || stereo == StereoMode::linked || stereo == StereoMode::leftRight)
            return;

        for (int i = 0; i < n; ++i)
        {
            const auto l = block[0][i], r = block[1][i];
            block[0][i] = 0.5f * (l + r);
            block[1][i] = 0.5f * (l - r);
        }
    }

    void ToneShaper::decode (float* const* block, std::size_t chans, int n) noexcept
    {
        if (chans < 2 || stereo == StereoMode::linked || stereo == StereoMode::leftRight)
            return;

        for (int i = 0; i < n; ++i)
        {
            const auto m = block[0][i], s = block[1][i];
            block[0][i] = m + s;
            block[1][i] = m - s;
        }
    }

    void ToneShaper::applyPath (float* const* block, const float* const* key, std::size_t chans, int n) noexcept
    {
        const auto samples = static_cast<std::size_t> (n);

        if (chans < 2 || (stereo != StereoMode::midOnly && stereo != StereoMode::sideOnly))
        {
            active->process (block, key, chans, samples);
            return;
        }

        // One channel shaped, the other only delayed to stay in line with it.
        const auto shaped = stereo == StereoMode::midOnly ? 0u : 1u;
        const auto passed = 1u - shaped;
        float* one[] = { block[shaped] };
        const float* oneKey[] = { key != nullptr ? key[shaped] : nullptr };
        active->process (one, key != nullptr ? oneKey : nullptr, 1, samples);

        for (std::size_t i = 0; i < samples; ++i)
            block[passed][i] = passDelay[passed].process (block[passed][i]);
    }

    int ToneShaper::latencySamples() const noexcept
    {
        return static_cast<int> (active->latency());
    }

    float ToneShaper::nextSwitchGain() noexcept
    {
        switch (switching)
        {
            case Switch::none:
                return 1.0f;

            case Switch::fadingOut:
                switchGain = std::max (0.0f, switchGain - switchStep);
                return switchGain;

            case Switch::holding:
                if (holdLeft > 0)
                    --holdLeft;
                else
                    switching = Switch::fadingIn;
                return 0.0f;

            case Switch::fadingIn:
                switchGain = std::min (1.0f, switchGain + switchStep);
                if (switchGain >= 1.0f)
                    switching = Switch::none;
                return switchGain;
        }

        return 1.0f;
    }

    void ToneShaper::process (float* const* channels, int numChannels, int numSamples, const float* const* key, int keyChannels) noexcept
    {
        const auto chans = std::min (static_cast<std::size_t> (std::max (numChannels, 0)), maxChannels);
        const auto keyChans = std::min (static_cast<std::size_t> (std::max (keyChannels, 0)), maxChannels);
        keyedNow = params.sidechain && key != nullptr && keyChans > 0 && chans > 0;
        auto done = 0;

        if (numSamples > 0)
            fresh = false;

        while (done < numSamples)
        {
            const auto n = std::min (numSamples - done, maxBlock);

            // Quality or stereo mode changed: fade out, switch once silent, hold while the new
            // path fills, fade in. Turned back before the switch: fade straight back in.
            const auto matches = structureMatches();
            if (! matches && (switching == Switch::none || switching == Switch::fadingIn))
                switching = Switch::fadingOut;
            else if (matches && switching == Switch::fadingOut)
                switching = Switch::fadingIn;

            if ((switching == Switch::fadingOut && switchGain <= 0.0f) || (switching == Switch::holding && ! matches))
            {
                applyStructure();
                switching = Switch::holding;
                holdLeft = active->latency();
                holdLonger = false;
            }

            // With Look-ahead off, Normal and High apply each frame's gains lookAheadFrames hops
            // (one FFT size) after it, so the new path's first frames after its reset carry none:
            // hold one FFT size more, until the first gains worked out reach the output. Checked
            // every block, since Look-ahead can change during the hold; once longer, it stays so.
            if (switching == Switch::holding && ! holdLonger && ! params.lookAhead && active != &lowLatency)
            {
                holdLeft += active->latency();
                holdLonger = true;
            }

            float* block[maxChannels] {};

            for (std::size_t ch = 0; ch < chans; ++ch)
            {
                block[ch] = channels[ch] + done;

                // A host or plug-in upstream can send NaN, infinity or extreme finite values.
                // Let them in and every filter and average downstream holds them for good, so
                // non-finite becomes silence and extreme magnitudes are clamped here.
                for (int i = 0; i < n; ++i)
                    block[ch][i] = sanitiseSample (block[ch][i]);

                auto& d = dry[ch];
                for (int i = 0; i < n; ++i)
                    d[static_cast<std::size_t> (i)] = dryDelay[ch].process (block[ch][i]);
            }

            float* keyBlock[maxChannels] {};
            if (keyedNow)
                prepareKey (key, keyChans, done, chans, n, keyBlock);

            // Capture hears what the analysis hears: the key when there is one.
            listen (keyedNow ? keyBlock : block, chans, n);
            encode (block, chans, n);

            if (keyedNow)
                encode (keyBlock, chans, n);

            applyPath (block, keyedNow ? keyBlock : nullptr, chans, n);
            decode (block, chans, n);

            float* dryBlock[maxChannels] {};
            for (std::size_t ch = 0; ch < chans; ++ch)
                dryBlock[ch] = dry[ch].data();

            colour.process (block, dryBlock, chans, static_cast<std::size_t> (n));

            for (int i = 0; i < n; ++i)
            {
                const auto m = mix.next();
                const auto g = output.next();
                const auto deltaAmount = deltaBlend.next();
                const auto fade = nextSwitchGain();

                // Auto-gain: the wet's loudness matched to the dry's over about three seconds,
                // within 12 dB, gliding over half a second. Held through silence.
                if (params.autoGain)
                {
                    double dryPower = 0.0, wetPower = 0.0;
                    for (std::size_t ch = 0; ch < chans; ++ch)
                    {
                        const auto kd = dryWeighting[ch].process (dry[ch][static_cast<std::size_t> (i)]);
                        const auto kw = wetWeighting[ch].process (block[ch][i]);
                        dryPower += static_cast<double> (kd) * kd;
                        wetPower += static_cast<double> (kw) * kw;
                    }

                    if (std::isfinite (dryPower) && std::isfinite (wetPower))
                    {
                        dryLoudness = dryPower + loudnessCoeff * (dryLoudness - dryPower);
                        wetLoudness = wetPower + loudnessCoeff * (wetLoudness - wetPower);
                    }
                }

                auto wanted = 1.0f;
                if (params.autoGain && std::isfinite (dryLoudness) && std::isfinite (wetLoudness)
                    && dryLoudness > 1.0e-10 && wetLoudness > 1.0e-10)
                {
                    const auto ratio = std::sqrt (dryLoudness / wetLoudness);
                    if (std::isfinite (ratio))
                        wanted = static_cast<float> (std::clamp (ratio, 0.25, 4.0));
                }

                if (std::isfinite (wanted))
                    autoGainValue = wanted + autoGainCoeff * (autoGainValue - wanted);

                for (std::size_t ch = 0; ch < chans; ++ch)
                {
                    const auto wet = block[ch][i] * autoGainValue;
                    const auto d = dry[ch][static_cast<std::size_t> (i)];
                    const auto out = (d + m * (wet - d)) * g;

                    // Delta: the output less the dry, so the two add back up to the output.
                    block[ch][i] = (out - deltaAmount * d) * fade;
                }
            }

            done += n;
        }
    }
} // namespace unfurl
