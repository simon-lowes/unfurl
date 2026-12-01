#include "PluginProcessor.h"

namespace unfurl
{
    UnfurlProcessor::UnfurlProcessor()
        : AudioProcessor (BusesProperties()
                              .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                              .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
          parameters (*this, nullptr, "Unfurl", createParameterLayout()),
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
    }

    juce::AudioProcessorEditor* UnfurlProcessor::createEditor()
    {
        // The generic editor until Unfurl's own interface lands (M6).
        return new juce::GenericAudioProcessorEditor (*this);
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
