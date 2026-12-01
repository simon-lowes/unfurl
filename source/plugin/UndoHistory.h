#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <vector>

namespace unfurl
{
    /** Undo and redo for the changes made in Unfurl's own interface, and only those.

        A change is recorded when it is made as a gesture (a knob drag, a click, a typed value,
        a handle in the display) or inside a Scope (a preset, an A/B flip), as one step from
        the values before it to the values after. Host automation makes no gestures, so it
        never reaches the history. Message thread only. */
    class UndoHistory final : private juce::AudioProcessorParameter::Listener
    {
    public:
        explicit UndoHistory (juce::AudioProcessor& processor);
        ~UndoHistory() override;

        bool canUndo() const { return manager.canUndo(); }
        bool canRedo() const { return manager.canRedo(); }
        bool undo() { return manager.undo(); }
        bool redo() { return manager.redo(); }
        void clear() { manager.clearUndoHistory(); }

        /** Everything changed while one of these exists is a single step. */
        class Scope
        {
        public:
            explicit Scope (UndoHistory& h) : history (h) { history.begin(); }
            ~Scope() { history.end(); }

        private:
            UndoHistory& history;
            JUCE_DECLARE_NON_COPYABLE (Scope)
        };

    private:
        struct Step;
        struct Change
        {
            int index;
            float from, to;
        };

        void begin();
        void end();
        std::vector<float> snapshot() const;
        void apply (const std::vector<Change>& changes, bool backwards);

        void parameterValueChanged (int, float) override {}
        void parameterGestureChanged (int, bool starting) override;

        juce::AudioProcessor& processor;
        juce::UndoManager manager { 2000, 30 };   // a step counts 10 units: about 200 steps
        std::vector<float> before;
        int open = 0;
        bool applying = false;
    };
} // namespace unfurl
