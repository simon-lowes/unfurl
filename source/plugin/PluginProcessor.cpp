#include "PluginEditor.h"
#include "PluginProcessor.h"

#include <cmath>
#include <exception>
#include <utility>

namespace unfurl
{
    UnfurlProcessor::UnfurlProcessor()
        : AudioProcessor (BusesProperties()
                              .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                              .withOutput ("Output", juce::AudioChannelSet::stereo(), true)
                              // Off until the host or the user turns it on: a session from
                              // before it existed loads with the same layout it had.
                              .withInput ("Sidechain", juce::AudioChannelSet::stereo(), false)),
          // No undo manager here: the history records only the interface's own changes,
          // never the host's automation (UndoHistory).
          parameters (*this, nullptr, "Unfurl", createParameterLayout()),
          reader (parameters)
    {
        // Something sensible before the host prepares: the default quality at 48 kHz.
        prepareToPlay (48000.0, 512);
        startTimerHz (10);
    }

    UnfurlProcessor::~UnfurlProcessor()
    {
        stopTimer();
        fileState->stop.store (true, std::memory_order_release);
        if (fileReader != nullptr)
        {
            fileReader->removeAllJobs (true, 10000);
            fileReader.reset();
        }
    }

    void UnfurlProcessor::prepareToPlay (double newSampleRate, int samplesPerBlock)
    {
        constexpr double defaultSampleRate = 48000.0;
        constexpr double minSampleRate = 8000.0;
        constexpr double maxSampleRate = 768000.0;
        const auto safeRate = (std::isfinite (newSampleRate) && newSampleRate >= minSampleRate && newSampleRate <= maxSampleRate)
                                  ? newSampleRate
                                  : defaultSampleRate;
        const auto safeBlock = juce::jmax (1, samplesPerBlock);

        sampleRate.store (safeRate, std::memory_order_release);
        shaper.prepare (safeRate, safeBlock, getTotalNumOutputChannels());
        shaper.setParameters (reader.read());
        shaper.reset();

        const auto maxLatency = static_cast<std::size_t> (ToneShaper::latencyFor (Quality::high, safeRate));
        for (auto& d : bypassDelay)
            d.prepare (maxLatency);
        bypassScratch.setSize (2, safeBlock);

        updateLatency();
    }

    void UnfurlProcessor::updateLatency()
    {
        const std::lock_guard<std::mutex> lock (latencyLock);
        const auto rate = sampleRate.load (std::memory_order_acquire);
        const auto latency = ToneShaper::latencyFor (reader.read().quality, rate);
        if (latency != getLatencySamples())
            setLatencySamples (latency);
    }

    void UnfurlProcessor::applyParameters() noexcept
    {
        auto p = reader.read();
        p.capturing = capturing.load (std::memory_order_relaxed);
        shaper.setParameters (p);
    }

    void UnfurlProcessor::exchangeCapturedTarget() noexcept
    {
        // A session's curve in; a finished capture out.
        if (curveToEngine.update())
            shaper.setCapturedTarget (curveToEngine.front().points.data(), curveToEngine.front().count);

        capturedSeconds.store (static_cast<float> (shaper.secondsCaptured()), std::memory_order_relaxed);

        if (shaper.capturedSerial() != lastCaptureSerial)
        {
            lastCaptureSerial = shaper.capturedSerial();
            auto& out = curveFromEngine.back();
            out.count = shaper.capturedTarget (out.points.data(), out.points.size());
            curveFromEngine.publish();
        }
    }

    juce::String UnfurlProcessor::capturedTargetText() const
    {
        const std::lock_guard<std::mutex> lock (stateLock);
        return parameters.state.getProperty (capturedTargetProperty).toString();
    }

    bool UnfurlProcessor::hasCapturedTarget() const
    {
        return ! parseCapturedTarget (capturedTargetText()).empty();
    }

    juce::String UnfurlProcessor::formatCapturedTarget (const TargetCurve::Point* points, std::size_t count)
    {
        juce::StringArray pairs;
        for (std::size_t i = 0; i < count; ++i)
            pairs.add (juce::String (points[i].hz, 2) + ":" + juce::String (points[i].db, 3));
        return pairs.joinIntoString (" ");
    }

    std::vector<TargetCurve::Point> UnfurlProcessor::parseCapturedTarget (const juce::String& text)
    {
        std::vector<TargetCurve::Point> points;
        for (const auto& pair : juce::StringArray::fromTokens (text, " ", ""))
        {
            if (pair.isEmpty())
                continue;

            const auto hz = pair.upToFirstOccurrenceOf (":", false, false).trim();
            const auto db = pair.fromFirstOccurrenceOf (":", false, false).trim();
            if (! pair.containsChar (':') || ! hz.containsOnly ("0123456789.eE+-") || ! db.containsOnly ("0123456789.eE+-")
                || hz.isEmpty() || db.isEmpty() || points.size() == TargetCurve::maxCapturedPoints)
                return {};

            const TargetCurve::Point p { hz.getFloatValue(), db.getFloatValue() };
            if (! std::isfinite (p.hz) || ! std::isfinite (p.db) || p.hz <= 0.0f || std::abs (p.db) > 200.0f
                || (! points.empty() && p.hz <= points.back().hz))
                return {};

            points.push_back (p);
        }

        return points.size() >= 2 ? points : std::vector<TargetCurve::Point> {};
    }

    void UnfurlProcessor::syncCapturedTarget()
    {
        bool enableCaptured = false;

        {
            const std::lock_guard<std::mutex> lock (stateLock);

            // A capture finished: keep it in the session and select it.
            if (curveFromEngine.update() && curveFromEngine.front().count > 0)
            {
                const auto& curve = curveFromEngine.front();
                // The engine has this curve already: not sent back to it.
                lastCurveSent = formatCapturedTarget (curve.points.data(), curve.count);
                parameters.state.setProperty (capturedTargetProperty, lastCurveSent, nullptr);
                enableCaptured = true;
            }

            // A file finished: a curve is kept and selected as a capture is; it reaches the engine below.
            std::optional<ReferenceFileCurve> fromFile;
            {
                const std::lock_guard<std::mutex> fileLock (fileState->resultLock);
                fromFile.swap (fileState->result);
            }
            if (fromFile.has_value())
            {
                fileError = fromFile->error;
                if (! fromFile->points.empty())
                {
                    parameters.state.setProperty (capturedTargetProperty,
                                                  formatCapturedTarget (fromFile->points.data(), fromFile->points.size()),
                                                  nullptr);
                    enableCaptured = true;
                }
            }

            // The session's curve changed (a session loaded, or the curve cleared): to the engine.
            const auto text = parameters.state.getProperty (capturedTargetProperty).toString();
            if (text != lastCurveSent)
            {
                lastCurveSent = text;
                const auto points = parseCapturedTarget (text);
                auto& out = curveToEngine.back();
                out.count = points.size();
                std::copy (points.begin(), points.end(), out.points.begin());
                curveToEngine.publish();
            }
        }

        if (enableCaptured)
            if (auto* use = parameters.getParameter (ids::useCaptured); use != nullptr && use->getValue() < 0.5f)
            {
                use->beginChangeGesture();
                use->setValueNotifyingHost (1.0f);
                use->endChangeGesture();
            }
    }

    bool UnfurlProcessor::captureFromFile (const juce::File& file)
    {
        return captureFromFiles (juce::Array<juce::File> { file });
    }

    bool UnfurlProcessor::captureFromFiles (const juce::Array<juce::File>& files)
    {
        if (isCapturing() || fileState->reading.exchange (true, std::memory_order_acq_rel))
            return false;

        try
        {
            auto shared = fileState;
            const std::lock_guard<std::mutex> lock (stateLock);
            fileError = {};
            if (fileReader == nullptr)
                fileReader = std::make_unique<juce::ThreadPool> (juce::ThreadPoolOptions {}.withThreadName ("Unfurl reference file").withNumberOfThreads (1));

            fileReader->addJob ([shared, files]
            {
                ReferenceFileCurve curve;
                try
                {
                    curve = captureReferenceFiles (files, [shared] { return shared->stop.load (std::memory_order_acquire); });
                }
                catch (const std::exception& e)
                {
                    curve.points.clear();
                    curve.error = juce::String ("Unfurl couldn't read the reference file: ") + e.what();
                }
                catch (...)
                {
                    curve.points.clear();
                    curve.error = "Unfurl couldn't read the reference file.";
                }

                {
                    const std::lock_guard<std::mutex> resultLock (shared->resultLock);
                    shared->result = std::move (curve);
                }
                shared->reading.store (false, std::memory_order_release);
            });
        }
        catch (...)
        {
            fileState->reading.store (false, std::memory_order_release);
            return false;
        }
        return true;
    }

    juce::String UnfurlProcessor::takeFileCaptureError()
    {
        const std::lock_guard<std::mutex> lock (stateLock);
        return std::exchange (fileError, juce::String {});
    }

    void UnfurlProcessor::releaseResources()
    {
    }

    bool UnfurlProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
    {
        const auto& in = layouts.getMainInputChannelSet();
        const auto& out = layouts.getMainOutputChannelSet();

        if (in != out)
            return false;

        if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
            return false;

        // The sidechain: off, mono or stereo, whatever the main layout.
        if (layouts.inputBuses.size() > 1)
        {
            const auto& key = layouts.getChannelSet (true, 1);
            return key.isDisabled() || key == juce::AudioChannelSet::mono() || key == juce::AudioChannelSet::stereo();
        }

        return true;
    }

    void UnfurlProcessor::processBlock (juce::AudioBuffer<float>& whole, juce::MidiBuffer&)
    {
        juce::ScopedNoDenormals noDenormals;

        for (auto ch = getTotalNumInputChannels(); ch < getTotalNumOutputChannels(); ++ch)
            whole.clear (ch, 0, whole.getNumSamples());

        // The main bus is shaped; the sidechain bus (when the host has it on) is only heard.
        auto buffer = getBusBuffer (whole, true, 0);
        const auto key = sidechainBuffer (whole);

        applyParameters();

        // The bypass delay hears the input while running too, so a bypass carries straight on
        // from the audio just heard.
        const auto delay = static_cast<std::size_t> (shaper.latencySamples());
        const auto channels = juce::jmin (buffer.getNumChannels(), static_cast<int> (bypassDelay.size()));
        for (int ch = 0; ch < channels; ++ch)
        {
            auto& d = bypassDelay[static_cast<std::size_t> (ch)];
            d.setDelay (delay);
            const auto* in = buffer.getReadPointer (ch);
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                d.process (in[i]);
        }

        exchangeCapturedTarget();
        shaper.process (buffer.getArrayOfWritePointers(), buffer.getNumChannels(), buffer.getNumSamples(),
                        key.getArrayOfReadPointers(), key.getNumChannels());
        exchangeCapturedTarget();
        publishDisplay();
    }

    juce::AudioBuffer<float> UnfurlProcessor::sidechainBuffer (juce::AudioBuffer<float>& whole)
    {
        if (getBusCount (true) < 2 || ! getBus (true, 1)->isEnabled())
            return {};

        return getBusBuffer (whole, true, 1);
    }

    void UnfurlProcessor::processBlockBypassed (juce::AudioBuffer<float>& whole, juce::MidiBuffer&)
    {
        juce::ScopedNoDenormals noDenormals;

        for (auto ch = getTotalNumInputChannels(); ch < getTotalNumOutputChannels(); ++ch)
            whole.clear (ch, 0, whole.getNumSamples());

        auto buffer = getBusBuffer (whole, true, 0);
        const auto key = sidechainBuffer (whole);

        applyParameters();
        const auto channels = juce::jmin (buffer.getNumChannels(), bypassScratch.getNumChannels());
        const auto delay = static_cast<std::size_t> (shaper.latencySamples());

        for (int start = 0; start < buffer.getNumSamples(); start += bypassScratch.getNumSamples())
        {
            const auto n = juce::jmin (bypassScratch.getNumSamples(), buffer.getNumSamples() - start);
            float* scratch[2] {};

            for (int ch = 0; ch < channels; ++ch)
            {
                auto* io = buffer.getWritePointer (ch, start);
                auto& d = bypassDelay[static_cast<std::size_t> (ch)];
                scratch[ch] = bypassScratch.getWritePointer (ch);
                d.setDelay (delay);

                for (int i = 0; i < n; ++i)
                {
                    scratch[ch][i] = io[i];
                    io[i] = d.process (io[i]);
                }
            }

            // The engine hears the input too (its output unused), so its analysis and delays
            // are current when the bypass ends.
            const float* keyBlock[2] {};
            for (int ch = 0; ch < juce::jmin (2, key.getNumChannels()); ++ch)
                keyBlock[ch] = key.getReadPointer (ch, start);

            exchangeCapturedTarget();
            shaper.process (scratch, channels, n, keyBlock, juce::jmin (2, key.getNumChannels()));
            exchangeCapturedTarget();
        }

        publishDisplay();
    }

    void UnfurlProcessor::publishDisplay() noexcept
    {
        const auto& path = shaper.activePath();
        if (path.framesProcessed() == lastDisplayedFrame)
            return;

        lastDisplayedFrame = path.framesProcessed();
        const auto& core = path.core (0);
        const auto bands = std::min (core.layout().numBands(), DisplayFrame::maxBands);

        auto& f = display.back();
        f.numBands = bands;
        f.frame = lastDisplayedFrame;
        f.sampleRate = core.layout().sampleRate();
        f.hasSignal = ! core.levels().empty() && core.levels()[0] > -149.0f;

        for (std::size_t b = 0; b < bands; ++b)
        {
            f.centresHz[b] = core.layout().centreHz (b);
            f.inputDb[b] = core.levels()[b];
            f.targetDb[b] = core.targetCurve().bandsDb()[b];
            f.gainDb[b] = core.bandGainsDb()[b];
            // Squash's part of the gain applied: its reduction weighted by Focus, as the engine
            // adds it (AdaptiveCore::updateBands()), so it is 0 where Focus leaves a band alone.
            f.squashDb[b] = core.squashDb()[b] * core.focusWeights()[b];
        }

        display.publish();
    }

    bool UnfurlProcessor::readDisplay (DisplayFrame& out)
    {
        if (! display.update())
            return false;

        out = display.front();
        return true;
    }

    juce::String UnfurlProcessor::aboutThisBuild()
    {
       #ifdef UNFURL_BUILD_NUMBER
        const juce::String buildNumber (UNFURL_BUILD_NUMBER), commit (UNFURL_COMMIT);
       #else
        const juce::String buildNumber, commit ("unknown");
       #endif
        return juce::String ("Unfurl ") + JucePlugin_VersionString + " beta, "
               + (buildNumber.isEmpty() ? juce::String ("local build") : "build " + buildNumber) + " (" + commit + ")";
    }

    const juce::String UnfurlProcessor::getProgramName (int index)
    {
        const auto& factory = PresetManager::factoryPresets();
        return juce::isPositiveAndBelow (index, static_cast<int> (factory.size())) ? juce::String (factory[static_cast<std::size_t> (index)].name) : juce::String();
    }

    juce::AudioProcessorEditor* UnfurlProcessor::createEditor()
    {
        return new UnfurlEditor (*this);
    }

    void UnfurlProcessor::getStateInformation (juce::MemoryBlock& destData)
    {
        // <UnfurlState version slot editorWidth editorHeight> <Unfurl> parameters </Unfurl>
        // <OtherSlot> the inactive A/B slot </OtherSlot> </UnfurlState>
        juce::ValueTree root ("UnfurlState");
        {
            const std::lock_guard<std::mutex> lock (stateLock);
            const auto presetSnapshot = presets.snapshotState();
            root.setProperty ("version", stateVersion, nullptr);
            root.setProperty ("slot", presetSnapshot.slot == PresetManager::Slot::b ? "b" : "a", nullptr);
            root.setProperty ("preset", presetSnapshot.name, nullptr);
            root.setProperty ("presetIndex", presetSnapshot.factoryIndex, nullptr);

            const auto size = editorSize.load();
            if (size.x > 0 && size.y > 0)
            {
                root.setProperty ("editorWidth", size.x, nullptr);
                root.setProperty ("editorHeight", size.y, nullptr);
            }

            root.appendChild (parameters.copyState(), nullptr);

            if (presetSnapshot.other.isValid())
            {
                juce::ValueTree slot ("OtherSlot");
                slot.appendChild (presetSnapshot.other.createCopy(), nullptr);
                root.appendChild (slot, nullptr);
            }
        }

        if (auto xml = root.createXml())
            copyXmlToBinary (*xml, destData);
    }

    void UnfurlProcessor::setStateInformation (const void* data, int sizeInBytes)
    {
        const auto xml = getXmlFromBinary (data, sizeInBytes);
        if (xml == nullptr)
            return;

        const auto root = juce::ValueTree::fromXml (*xml);
        const auto wrapped = root.hasType ("UnfurlState");
        const auto params = wrapped ? root.getChildWithName (parameters.state.getType())
                                    : root;   // early builds saved the parameter tree on its own

        // Nothing changes unless the session holds Unfurl's parameters. A session from a newer
        // build loads what this one knows: unknown parameters are ignored, missing ones play as
        // they did before they existed (legacyNormalised).
        if (! params.hasType (parameters.state.getType()))
            return;

        // Values outside a range, or not numbers, brought back into it (normalisedFromSaved)
        // before the tree goes anywhere near the parameters.
        auto cleaned = params.createCopy();
        for (auto* p : getParameters())
            if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p))
                if (auto child = cleaned.getChildWithProperty ("id", ranged->getParameterID()); child.isValid())
                    child.setProperty ("value", ranged->convertFrom0to1 (normalisedFromTree (*ranged, params)), nullptr);

        {
            const std::lock_guard<std::mutex> lock (stateLock);
            if (wrapped)
            {
                editorSize = { static_cast<int> (root.getProperty ("editorWidth", 0)), static_cast<int> (root.getProperty ("editorHeight", 0)) };
                presets.restoreSlots (root.getProperty ("slot", "a").toString() == "b" ? PresetManager::Slot::b : PresetManager::Slot::a,
                                      root.getChildWithName ("OtherSlot").getChild (0));
                presets.restoreCurrent (static_cast<int> (root.getProperty ("presetIndex", -1)), root.getProperty ("preset", {}).toString());
            }

            parameters.replaceState (cleaned);
        }

        // Every parameter set explicitly from the session, so each one's value is exactly what
        // was saved (replaceState skips one whose stored value already reads the same, which
        // leaves a switch at, say, 0.28 rather than 0). Parameters a session doesn't mention
        // play as the plug-in did before they existed, or before their default changed
        // (legacyNormalised). Read from the session as loaded, not from `cleaned`: the
        // parameter tree now shares it, and has added the missing parameters at their defaults.
        for (auto* p : getParameters())
            if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p))
                ranged->setValueNotifyingHost (normalisedFromTree (*ranged, params));

        history.clear();
        presets.noteExternalChange();
        updateLatency();
        syncCapturedTarget();
    }
} // namespace unfurl

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new unfurl::UnfurlProcessor();
}
