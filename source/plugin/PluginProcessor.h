#pragma once

#include "DisplayData.h"
#include "Parameters.h"
#include "PresetManager.h"
#include "UndoHistory.h"

#include <unfurl/DelayLine.h>
#include <unfurl/ToneShaper.h>
#include <unfurl/TripleBuffer.h>

#include <juce_audio_processors/juce_audio_processors.h>

namespace unfurl
{
    class UnfurlProcessor final : public juce::AudioProcessor, private juce::Timer
    {
    public:
        UnfurlProcessor();
        ~UnfurlProcessor() override;

        void prepareToPlay (double sampleRate, int samplesPerBlock) override;
        void releaseResources() override;
        bool isBusesLayoutSupported (const BusesLayout& layouts) const override;

        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        using AudioProcessor::processBlock;

        /** The host's bypass: the input, delayed by the reported latency so it stays in line
            with everything else, while the engine keeps listening so switching back is
            seamless. */
        void processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        using AudioProcessor::processBlockBypassed;

        juce::AudioProcessorEditor* createEditor() override;
        bool hasEditor() const override { return true; }

        const juce::String getName() const override { return JucePlugin_Name; }
        bool acceptsMidi() const override { return false; }
        bool producesMidi() const override { return false; }
        bool isMidiEffect() const override { return false; }
        double getTailLengthSeconds() const override { return 0.0; }

        int getNumPrograms() override { return presets.numFactoryPresets(); }
        int getCurrentProgram() override { return juce::jmax (0, presets.currentFactoryPreset()); }
        void setCurrentProgram (int index) override
        {
            presets.loadFactoryPreset (index);
            presets.noteExternalChange();
        }
        const juce::String getProgramName (int index) override;
        void changeProgramName (int, const juce::String&) override {}

        void getStateInformation (juce::MemoryBlock& destData) override;
        void setStateInformation (const void* data, int sizeInBytes) override;

        juce::AudioProcessorValueTreeState& state() noexcept { return parameters; }
        const ToneShaper& engine() const noexcept { return shaper; }
        PresetManager& presetManager() noexcept { return presets; }
        UndoHistory& undoHistory() noexcept { return history; }

        /** Reports the latency of the chosen quality to the host. Called from the message
            thread (a timer, and on prepare and session load), never from the audio thread:
            hosts answer a latency change by restarting the plug-in. */
        void updateLatency();

        /** The session's state format. Raise it when the format changes, and keep loading every
            older one (tests/plugin/StateTests.cpp). */
        static constexpr int stateVersion = 1;

        /** The editor's size, kept with the session. */
        juce::Point<int> editorSize { 0, 0 };

        /** Which build this is, for bug reports: "Unfurl 0.1.0 beta, build 57 (abc1234)". */
        static juce::String aboutThisBuild();

        /** The newest display frame, if there is one since the last call (interface thread only). */
        bool readDisplay (DisplayFrame& out);

    private:
        void timerCallback() override { updateLatency(); }
        void applyParameters() noexcept;
        void publishDisplay() noexcept;

        juce::AudioProcessorValueTreeState parameters;
        UndoHistory history { *this };
        PresetManager presets { parameters, history };
        TripleBuffer<DisplayFrame> display;
        std::size_t lastDisplayedFrame = 0;
        ParameterReader reader;
        ToneShaper shaper;

        double sampleRate = 48000.0;
        std::array<DelayLine, 2> bypassDelay;
        juce::AudioBuffer<float> bypassScratch;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UnfurlProcessor)
    };
} // namespace unfurl
