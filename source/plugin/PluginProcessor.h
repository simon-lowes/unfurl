#pragma once

#include "DisplayData.h"
#include "Parameters.h"
#include "PresetManager.h"

#include <unfurl/ToneShaper.h>
#include <unfurl/TripleBuffer.h>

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

        int getNumPrograms() override { return presets.numFactoryPresets(); }
        int getCurrentProgram() override { return juce::jmax (0, presets.currentFactoryPreset()); }
        void setCurrentProgram (int index) override { presets.loadFactoryPreset (index); }
        const juce::String getProgramName (int index) override;
        void changeProgramName (int, const juce::String&) override {}

        void getStateInformation (juce::MemoryBlock& destData) override;
        void setStateInformation (const void* data, int sizeInBytes) override;

        juce::AudioProcessorValueTreeState& state() noexcept { return parameters; }
        const ToneShaper& engine() const noexcept { return shaper; }
        PresetManager& presetManager() noexcept { return presets; }
        juce::UndoManager& undoManager() noexcept { return undo; }

        /** The session's state format. Raise it when the format changes, and keep loading every
            older one (tests/plugin/StateTests.cpp). */
        static constexpr int stateVersion = 1;

        /** The editor's size, kept with the session. */
        juce::Point<int> editorSize { 0, 0 };

        /** The newest display frame, if there is one since the last call (interface thread only). */
        bool readDisplay (DisplayFrame& out);

    private:
        void applyParameters() noexcept;
        void publishDisplay() noexcept;

        juce::UndoManager undo;
        juce::AudioProcessorValueTreeState parameters;
        PresetManager presets { parameters };
        TripleBuffer<DisplayFrame> display;
        std::size_t lastDisplayedFrame = 0;
        ParameterReader reader;
        ToneShaper shaper;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UnfurlProcessor)
    };
} // namespace unfurl
