#pragma once

#include "Parameters.h"

#include <unfurl/ToneShaper.h>

#include <juce_audio_processors/juce_audio_processors.h>

namespace unfurl
{
    class UnfurlProcessor final : public juce::AudioProcessor
    {
    public:
        UnfurlProcessor();
        ~UnfurlProcessor() override;

        void prepareToPlay (double sampleRate, int samplesPerBlock) override;
        void releaseResources() override;
        bool isBusesLayoutSupported (const BusesLayout& layouts) const override;

        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        using AudioProcessor::processBlock;

        juce::AudioProcessorEditor* createEditor() override;
        bool hasEditor() const override { return true; }

        const juce::String getName() const override { return JucePlugin_Name; }
        bool acceptsMidi() const override { return false; }
        bool producesMidi() const override { return false; }
        bool isMidiEffect() const override { return false; }
        double getTailLengthSeconds() const override { return 0.0; }

        int getNumPrograms() override { return 1; }
        int getCurrentProgram() override { return 0; }
        void setCurrentProgram (int) override {}
        const juce::String getProgramName (int) override { return "Default"; }
        void changeProgramName (int, const juce::String&) override {}

        void getStateInformation (juce::MemoryBlock& destData) override;
        void setStateInformation (const void* data, int sizeInBytes) override;

        juce::AudioProcessorValueTreeState& state() noexcept { return parameters; }
        const ToneShaper& engine() const noexcept { return shaper; }

    private:
        void applyParameters() noexcept;

        juce::AudioProcessorValueTreeState parameters;
        ParameterReader reader;
        ToneShaper shaper;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UnfurlProcessor)
    };
} // namespace unfurl
