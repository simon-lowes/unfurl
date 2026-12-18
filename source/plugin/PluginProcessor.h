#pragma once

#include "DisplayData.h"
#include "Parameters.h"
#include "PresetManager.h"
#include "ReferenceFile.h"
#include "UndoHistory.h"

#include <unfurl/DelayLine.h>
#include <unfurl/ToneShaper.h>
#include <unfurl/TripleBuffer.h>

#include <juce_audio_processors/juce_audio_processors.h>

#include <mutex>
#include <optional>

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

        /** Capture (message thread): while on, the engine learns the input's long-term balance
            (it hears no difference). Turning it off with at least
            TargetCapture::minimumSeconds heard makes that balance the Captured target and
            turns the Captured target switch on (ids::useCaptured); with less, nothing changes. The curve is kept in the session, on the
            parameter tree (capturedTargetProperty), one per instance: presets and A/B leave
            it alone. */
        void setCapturing (bool shouldCapture) noexcept { capturing.store (shouldCapture, std::memory_order_relaxed); }
        bool isCapturing() const noexcept { return capturing.load (std::memory_order_relaxed); }
        float secondsCaptured() const noexcept { return capturedSeconds.load (std::memory_order_relaxed); }
        bool hasCapturedTarget() const;
        static constexpr const char* capturedTargetProperty = "capturedTarget";

        /** The curve as kept in the session: "hz:dB" pairs separated by spaces, and back
            (malformed or empty text gives no points). */
        static juce::String formatCapturedTarget (const TargetCurve::Point* points, std::size_t count);
        static std::vector<TargetCurve::Point> parseCapturedTarget (const juce::String& text);

        /** Hands a finished capture to the session and a loaded session's curve to the engine.
            The editor doesn't need to be open: a timer calls it. */
        void syncCapturedTarget();

        /** Capture from a file (message thread): learns an audio file's long-term balance on
            a worker thread, as Capture would learn it from the file played through
            (captureReferenceFile()). When it is done, the next syncCapturedTarget() treats a
            curve exactly as a finished Capture: kept in the session and the Captured switch
            on. A file with no curve (unreadable, or under TargetCapture::minimumSeconds of
            sound) changes nothing, and takeFileCaptureError() says why. Refused (false) while
            Capture listens or another file is being read. Nothing is heard differently while
            it reads. */
        bool captureFromFile (const juce::File& file);
        /** Capture from several files at once (captureReferenceFiles()): their curves
            averaged into one target, each file counting the same. One file is exactly
            captureFromFile(). If any file makes no curve, nothing changes and
            takeFileCaptureError() names it. */
        bool captureFromFiles (const juce::Array<juce::File>& files);
        /** True from captureFromFile() until the worker has finished with the file. */
        bool isReadingFile() const noexcept { return readingFile.load (std::memory_order_acquire); }
        /** Why the last file made no curve; empty if it made one. Cleared once read. */
        juce::String takeFileCaptureError();

    private:
        void timerCallback() override { updateLatency(); syncCapturedTarget(); }
        void applyParameters() noexcept;
        void publishDisplay() noexcept;
        /** The sidechain bus's channels, or none when the host has it off. */
        juce::AudioBuffer<float> sidechainBuffer (juce::AudioBuffer<float>& whole);

        juce::AudioProcessorValueTreeState parameters;
        UndoHistory history { *this };
        PresetManager presets { parameters, history };
        TripleBuffer<DisplayFrame> display;
        std::size_t lastDisplayedFrame = 0;
        ParameterReader reader;
        ToneShaper shaper;

        // Capture: curves to and from the engine without locks (see setCapturing()).
        struct CapturedCurve
        {
            std::array<TargetCurve::Point, TargetCurve::maxCapturedPoints> points {};
            std::size_t count = 0;
        };
        TripleBuffer<CapturedCurve> curveFromEngine, curveToEngine;
        std::size_t lastCaptureSerial = 0;
        juce::String lastCurveSent;
        std::atomic<bool> capturing { false };
        std::atomic<float> capturedSeconds { 0.0f };
        void exchangeCapturedTarget() noexcept;
        /** A curve for the session's Captured target, with the switch turned on. */
        void keepCapturedCurve (const juce::String& text);

        // Capture from a file: one worker; its result waits here for the message thread.
        std::unique_ptr<juce::ThreadPool> fileReader; // made on first use: most instances never read a file
        std::atomic<bool> readingFile { false }, stopReadingFile { false };
        std::mutex fileResultLock;
        std::optional<ReferenceFileCurve> fileResult; // guarded by fileResultLock
        juce::String fileError;

        double sampleRate = 48000.0;
        std::array<DelayLine, 2> bypassDelay;
        juce::AudioBuffer<float> bypassScratch;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UnfurlProcessor)
    };
} // namespace unfurl
