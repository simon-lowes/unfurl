#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace unfurl
{
    UnfurlProcessor::UnfurlProcessor()
        : AudioProcessor (BusesProperties()
                              .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                              .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
          parameters (*this, &undo, "Unfurl", createParameterLayout()),
          reader (parameters)
    {
        // Something sensible before the host prepares: the latency of the default quality.
        shaper.prepare (48000.0, 512, 2);
        setLatencySamples (shaper.latencySamples());
    }

    UnfurlProcessor::~UnfurlProcessor() = default;

    void UnfurlProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
    {
        shaper.prepare (sampleRate, samplesPerBlock, getTotalNumOutputChannels());
        shaper.setParameters (reader.read());
        shaper.reset();
        setLatencySamples (shaper.latencySamples());
    }

    void UnfurlProcessor::applyParameters() noexcept
    {
        const auto latencyBefore = shaper.latencySamples();
        shaper.setParameters (reader.read());

        if (shaper.latencySamples() != latencyBefore)
            setLatencySamples (shaper.latencySamples());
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
        shaper.process (buffer.getArrayOfWritePointers(), buffer.getNumChannels(), buffer.getNumSamples());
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
        auto params = root;   // early builds saved the parameter tree on its own

        if (root.hasType ("UnfurlState"))
        {
            params = root.getChildWithName (parameters.state.getType());
            editorSize = { static_cast<int> (root.getProperty ("editorWidth", 0)), static_cast<int> (root.getProperty ("editorHeight", 0)) };
            presets.restoreSlots (root.getProperty ("slot", "a").toString() == "b" ? PresetManager::Slot::b : PresetManager::Slot::a,
                                  root.getChildWithName ("OtherSlot").getChild (0));
        }

        if (! params.hasType (parameters.state.getType()))
            return;

        parameters.replaceState (params);

        // Every parameter set explicitly from the session, so each one's value is exactly what
        // was saved (replaceState skips one whose stored value already reads the same, which
        // leaves a switch at, say, 0.28 rather than 0). Parameters a session doesn't mention
        // take their defaults, which are how the plugin played before they existed.
        for (auto* p : getParameters())
        {
            auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p);
            if (ranged == nullptr)
                continue;

            auto normalised = ranged->getDefaultValue();
            const auto child = params.getChildWithProperty ("id", ranged->getParameterID());
            if (child.isValid() && child.hasProperty ("value"))
                normalised = ranged->convertTo0to1 (static_cast<float> (child.getProperty ("value")));

            ranged->setValueNotifyingHost (normalised);
        }
    }
} // namespace unfurl

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new unfurl::UnfurlProcessor();
}
