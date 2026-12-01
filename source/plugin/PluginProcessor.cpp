#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace unfurl
{
    UnfurlProcessor::UnfurlProcessor()
        : AudioProcessor (BusesProperties()
                              .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                              .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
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
    }

    void UnfurlProcessor::prepareToPlay (double newSampleRate, int samplesPerBlock)
    {
        sampleRate = newSampleRate;
        shaper.prepare (sampleRate, samplesPerBlock, getTotalNumOutputChannels());
        shaper.setParameters (reader.read());
        shaper.reset();

        const auto maxLatency = static_cast<std::size_t> (ToneShaper::latencyFor (Quality::high, sampleRate));
        for (auto& d : bypassDelay)
            d.prepare (maxLatency);
        bypassScratch.setSize (2, juce::jmax (1, samplesPerBlock));

        updateLatency();
    }

    void UnfurlProcessor::updateLatency()
    {
        const auto latency = ToneShaper::latencyFor (reader.read().quality, sampleRate);
        if (latency != getLatencySamples())
            setLatencySamples (latency);
    }

    void UnfurlProcessor::applyParameters() noexcept
    {
        shaper.setParameters (reader.read());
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

        return out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo();
    }

    void UnfurlProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
    {
        juce::ScopedNoDenormals noDenormals;

        for (auto ch = getTotalNumInputChannels(); ch < getTotalNumOutputChannels(); ++ch)
            buffer.clear (ch, 0, buffer.getNumSamples());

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

        shaper.process (buffer.getArrayOfWritePointers(), buffer.getNumChannels(), buffer.getNumSamples());
        publishDisplay();
    }

    void UnfurlProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
    {
        juce::ScopedNoDenormals noDenormals;

        for (auto ch = getTotalNumInputChannels(); ch < getTotalNumOutputChannels(); ++ch)
            buffer.clear (ch, 0, buffer.getNumSamples());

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
            shaper.process (scratch, channels, n);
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
        f.hasSignal = ! core.levels().empty() && core.levels()[0] > -149.0f;

        for (std::size_t b = 0; b < bands; ++b)
        {
            f.centresHz[b] = core.layout().centreHz (b);
            f.inputDb[b] = core.levels()[b];
            f.targetDb[b] = core.targetCurve().bandsDb()[b];
            f.gainDb[b] = core.bandGainsDb()[b];
            f.squashDb[b] = core.squashDb()[b];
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
        root.setProperty ("version", stateVersion, nullptr);
        root.setProperty ("slot", presets.activeSlot() == PresetManager::Slot::b ? "b" : "a", nullptr);
        root.setProperty ("preset", presets.currentName(), nullptr);
        root.setProperty ("presetIndex", presets.currentFactoryPreset(), nullptr);

        if (editorSize.x > 0 && editorSize.y > 0)
        {
            root.setProperty ("editorWidth", editorSize.x, nullptr);
            root.setProperty ("editorHeight", editorSize.y, nullptr);
        }

        root.appendChild (parameters.copyState(), nullptr);

        if (const auto other = presets.otherSlotState(); other.isValid())
        {
            juce::ValueTree slot ("OtherSlot");
            slot.appendChild (other.createCopy(), nullptr);
            root.appendChild (slot, nullptr);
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
        // build loads what this one knows: unknown parameters are ignored, missing ones take
        // their defaults.
        if (! params.hasType (parameters.state.getType()))
            return;

        if (wrapped)
        {
            editorSize = { static_cast<int> (root.getProperty ("editorWidth", 0)), static_cast<int> (root.getProperty ("editorHeight", 0)) };
            presets.restoreSlots (root.getProperty ("slot", "a").toString() == "b" ? PresetManager::Slot::b : PresetManager::Slot::a,
                                  root.getChildWithName ("OtherSlot").getChild (0));
            presets.restoreCurrent (static_cast<int> (root.getProperty ("presetIndex", -1)), root.getProperty ("preset", {}).toString());
        }

        // Values outside a range, or not numbers, brought back into it (normalisedFromSaved)
        // before the tree goes anywhere near the parameters.
        auto cleaned = params.createCopy();
        for (auto* p : getParameters())
            if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p))
                if (auto child = cleaned.getChildWithProperty ("id", ranged->getParameterID()); child.isValid())
                    child.setProperty ("value", ranged->convertFrom0to1 (normalisedFromTree (*ranged, params)), nullptr);

        parameters.replaceState (cleaned);

        // Every parameter set explicitly from the session, so each one's value is exactly what
        // was saved (replaceState skips one whose stored value already reads the same, which
        // leaves a switch at, say, 0.28 rather than 0). Parameters a session doesn't mention
        // take their defaults, which are how the plugin played before they existed.
        for (auto* p : getParameters())
            if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p))
                ranged->setValueNotifyingHost (normalisedFromTree (*ranged, cleaned));

        history.clear();
        presets.noteExternalChange();
        updateLatency();
    }
} // namespace unfurl

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new unfurl::UnfurlProcessor();
}
