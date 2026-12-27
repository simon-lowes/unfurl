#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <functional>
#include <mutex>
#include <vector>

namespace unfurl
{
    /** Undo and redo for the changes made in Unfurl's own interface, and only those.

        A change is recorded when it is made as a gesture (a knob drag, a click, a typed value,
        a handle in the display) or inside a Scope (a preset, an A/B flip), as one step holding
        the parameters it changed, before and after. Host automation makes no gestures, so it
        never reaches the history, and undoing a step leaves the parameters it didn't touch
        alone. Redoing a step sets its parameters in the order they first changed, and undoing
        it in the reverse order, so a step that set each parameter once passes back through the
        states it was made through (the Target menu relies on that). Gestures are tracked per
        parameter, so one left open (a drag cut short when the window closes) can't stop later
        changes being recorded. Message thread only: anything from another thread is not
        recorded (and costs that thread one check); clear() is synchronised for off-thread
        session loads, and noting the order of a value change never waits for it. */
    class UndoHistory final : private juce::AudioProcessorParameter::Listener
    {
    public:
        explicit UndoHistory (juce::AudioProcessor& processor);
        ~UndoHistory() override;

        bool canUndo() const;
        bool canRedo() const;
        bool undo();
        bool redo();

        /** Forgets every step, and any gesture still open (a session was loaded). */
        void clear();

        /** Ends, towards the host too, every gesture still open: for an editor closing in the
            middle of a drag. What changed so far becomes a step. */
        void endOpenGestures();

        /** Everything changed while one of these exists is a single step. Undoing it also runs
            undoExtra, redoing it redoExtra: for state that isn't a parameter (which A/B slot
            is active, the preset's name). */
        class Scope
        {
        public:
            explicit Scope (UndoHistory& h, std::function<void()> undoExtra = {}, std::function<void()> redoExtra = {})
                : history (h), active (history.beginScope (std::move (undoExtra), std::move (redoExtra)))
            {
            }

            ~Scope()
            {
                if (active)
                    history.endScope();
            }

        private:
            UndoHistory& history;
            const bool active;
            JUCE_DECLARE_NON_COPYABLE (Scope)
        };

    private:
        struct Step;
        struct Change
        {
            int index;
            float from, to;
        };

        bool beginScope (std::function<void()> undoExtra, std::function<void()> redoExtra);
        void endScope();
        bool isOpen() const;
        void opening();
        void forgetOrder();
        void commitIfClosed();
        std::vector<float> snapshot() const;
        void apply (const std::vector<Change>& changes, bool backwards);

        void parameterValueChanged (int index, float) override;
        void parameterGestureChanged (int index, bool starting) override;

        juce::AudioProcessor& processor;
        mutable std::recursive_mutex lock;
        juce::UndoManager manager { 2000, 30 };   // a step counts 10 units: about 200 steps
        std::vector<char> gesturing;              // per parameter: a gesture is open
        int scopes = 0;
        std::vector<float> before;
        std::vector<int> order;                   // the open step's parameters, as they first changed
        std::vector<char> ordered;                // per parameter: in order already
        std::vector<std::function<void()>> undoExtras, redoExtras;
        bool applying = false;
    };
} // namespace unfurl
