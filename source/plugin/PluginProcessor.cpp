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
        if (auto xml = parameters.copyState().createXml())
            copyXmlToBinary (*xml, destData);
    }

    void UnfurlProcessor::setStateInformation (const void* data, int sizeInBytes)
    {
        if (auto xml = getXmlFromBinary (data, sizeInBytes))
            if (xml->hasTagName (parameters.state.getType()))
                parameters.replaceState (juce::ValueTree::fromXml (*xml));
    }
} // namespace unfurl

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new unfurl::UnfurlProcessor();
}
