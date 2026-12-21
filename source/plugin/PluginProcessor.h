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

#include <atomic>
#include <cstdint>
#include <memory>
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

        /** Lock-free atomic point storage for the editor's size, kept with the session. */
        class AtomicPoint
        {
        public:
            AtomicPoint() noexcept = default;
            explicit AtomicPoint (int width, int height) noexcept { store ({ width, height }); }
            explicit AtomicPoint (juce::Point<int> p) noexcept { store (p); }
            AtomicPoint (const AtomicPoint&) = delete;
            AtomicPoint& operator= (const AtomicPoint&) = delete;

            AtomicPoint& operator= (juce::Point<int> p) noexcept
            {
                store (p);
                return *this;
            }

            operator juce::Point<int>() const noexcept { return load(); }

            juce::Point<int> load() const noexcept
            {
                const auto bits = packed.load (std::memory_order_acquire);
                const auto x = static_cast<int> (static_cast<std::int32_t> (static_cast<std::uint32_t> (bits >> 32)));
                const auto y = static_cast<int> (static_cast<std::int32_t> (static_cast<std::uint32_t> (bits & 0xffffffffu)));
                return { x, y };
            }

            void store (juce::Point<int> p) noexcept
            {
                const auto hi = static_cast<std::uint64_t> (static_cast<std::uint32_t> (static_cast<std::int32_t> (p.x)));
                const auto lo = static_cast<std::uint64_t> (static_cast<std::uint32_t> (static_cast<std::int32_t> (p.y)));
                packed.store ((hi << 32) | lo, std::memory_order_release);
            }

            bool operator== (juce::Point<int> other) const noexcept { return load() == other; }
            bool operator!= (juce::Point<int> other) const noexcept { return load() != other; }

        private:
            std::atomic<std::uint64_t> packed { 0 };
        };

        /** The editor's size, kept with the session. */
        AtomicPoint editorSize { 0, 0 };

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
        juce::String capturedTargetText() const;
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
        bool isReadingFile() const noexcept { return fileState->reading.load (std::memory_order_acquire); }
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

        // Non-audio-thread synchronisation: serialises state load/save, captured target sync
        // (preserving SPSC TripleBuffer contracts), and latency updates. Never taken on the
        // audio thread.
        mutable std::mutex stateLock;
        std::mutex latencyLock;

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

        // Capture from a file: shared state owned via shared_ptr so a stalled worker can never
        // dereference a destroyed processor; fileReader is declared last so it tears down first.
        struct FileCaptureState
        {
            std::atomic<bool> reading { false };
            std::atomic<bool> stop { false };
            std::mutex resultLock;
            std::optional<ReferenceFileCurve> result; // guarded by resultLock
        };
        std::shared_ptr<FileCaptureState> fileState { std::make_shared<FileCaptureState>() };
        juce::String fileError; // guarded by stateLock

        std::atomic<double> sampleRate { 48000.0 };
        std::array<DelayLine, 2> bypassDelay;
        juce::AudioBuffer<float> bypassScratch;

        // Declared last so the thread pool stops and joins before any member it relies on is destroyed.
        std::unique_ptr<juce::ThreadPool> fileReader; // made on first use: most instances never read a file

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UnfurlProcessor)
    };
} // namespace unfurl
