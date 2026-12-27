#include "UndoHistory.h"

#include <algorithm>

namespace unfurl
{
    struct UndoHistory::Step final : juce::UndoableAction
    {
        Step (UndoHistory& h, std::vector<Change> c, std::vector<std::function<void()>> u, std::vector<std::function<void()>> r)
            : history (h), changes (std::move (c)), undoExtras (std::move (u)), redoExtras (std::move (r))
        {
        }

        bool perform() override
        {
            // The first time, it has already happened.
            if (! done)
            {
                done = true;
                return true;
            }

            history.apply (changes, false);
            for (auto& f : redoExtras)
                f();
            return true;
        }

        bool undo() override
        {
            history.apply (changes, true);
            for (auto it = undoExtras.rbegin(); it != undoExtras.rend(); ++it)
                (*it)();
            return true;
        }

        UndoHistory& history;
        std::vector<Change> changes;
        std::vector<std::function<void()>> undoExtras, redoExtras;
        bool done = false;
    };

    UndoHistory::UndoHistory (juce::AudioProcessor& p)
        : processor (p)
    {
        const auto count = static_cast<std::size_t> (processor.getParameters().size());
        gesturing.assign (count, 0);
        ordered.assign (count, 0);
        order.reserve (count);   // so recording the order never allocates
        for (auto* parameter : processor.getParameters())
            parameter->addListener (this);
    }

    UndoHistory::~UndoHistory()
    {
        for (auto* parameter : processor.getParameters())
            parameter->removeListener (this);
    }

    std::vector<float> UndoHistory::snapshot() const
    {
        std::vector<float> values;
        for (auto* parameter : processor.getParameters())
            values.push_back (parameter->getValue());
        return values;
    }

    void UndoHistory::apply (const std::vector<Change>& changes, bool backwards)
    {
        const juce::ScopedValueSetter<bool> applyingNow (applying, true);
        const auto& parameters = processor.getParameters();

        const auto set = [&parameters] (int index, float value)
        {
            auto* parameter = parameters[index];
            if (parameter == nullptr || juce::exactlyEqual (parameter->getValue(), value))
                return;

            parameter->beginChangeGesture();
            parameter->setValueNotifyingHost (value);
            parameter->endChangeGesture();
        };

        // Redo in the order the step was made, undo in reverse.
        if (backwards)
            for (auto it = changes.rbegin(); it != changes.rend(); ++it)
                set (it->index, it->from);
        else
            for (const auto& change : changes)
                set (change.index, change.to);
    }

    void UndoHistory::forgetOrder()
    {
        for (const auto index : order)
            ordered[static_cast<std::size_t> (index)] = 0;
        order.clear();
    }

    bool UndoHistory::isOpen() const
    {
        return scopes > 0 || std::any_of (gesturing.begin(), gesturing.end(), [] (char g) { return g != 0; });
    }

    void UndoHistory::opening()
    {
        if (! isOpen())
        {
            before = snapshot();
            forgetOrder();
            undoExtras.clear();
            redoExtras.clear();
        }
    }

    void UndoHistory::commitIfClosed()
    {
        if (isOpen())
            return;

        // Only the parameters this step changed, so undoing it leaves the rest (automation's
        // values, say) as they are; in the order they first changed, then any that changed
        // unseen (from another thread) by index.
        const auto after = snapshot();
        const auto count = std::min (after.size(), before.size());
        std::vector<Change> changes;
        std::vector<char> added (count, 0);
        const auto add = [&] (std::size_t i)
        {
            if (i < count && added[i] == 0 && ! juce::exactlyEqual (before[i], after[i]))
            {
                added[i] = 1;
                changes.push_back ({ static_cast<int> (i), before[i], after[i] });
            }
        };
        for (const auto index : order)
            add (static_cast<std::size_t> (index));
        for (std::size_t i = 0; i < count; ++i)
            add (i);
        forgetOrder();

        if (changes.empty() && undoExtras.empty())
            return;

        manager.beginNewTransaction();
        manager.perform (new Step (*this, std::move (changes), std::move (undoExtras), std::move (redoExtras)));
        undoExtras.clear();
        redoExtras.clear();
    }

    bool UndoHistory::canUndo() const
    {
        const std::lock_guard<std::recursive_mutex> guard (lock);
        return manager.canUndo();
    }

    bool UndoHistory::canRedo() const
    {
        const std::lock_guard<std::recursive_mutex> guard (lock);
        return manager.canRedo();
    }

    bool UndoHistory::undo()
    {
        const std::lock_guard<std::recursive_mutex> guard (lock);
        return manager.undo();
    }

    bool UndoHistory::redo()
    {
        const std::lock_guard<std::recursive_mutex> guard (lock);
        return manager.redo();
    }

    bool UndoHistory::beginScope (std::function<void()> undoExtra, std::function<void()> redoExtra)
    {
        if (! juce::MessageManager::existsAndIsCurrentThread())
            return false;

        const std::lock_guard<std::recursive_mutex> guard (lock);
        if (applying)
            return false;

        opening();
        ++scopes;
        if (undoExtra)
            undoExtras.push_back (std::move (undoExtra));
        if (redoExtra)
            redoExtras.push_back (std::move (redoExtra));
        return true;
    }

    void UndoHistory::endScope()
    {
        const std::lock_guard<std::recursive_mutex> guard (lock);
        scopes = std::max (0, scopes - 1);
        commitIfClosed();
    }

    void UndoHistory::parameterValueChanged (int index, float)
    {
        // Host automation can arrive on the audio thread: only the message thread goes on.
        if (! juce::MessageManager::existsAndIsCurrentThread())
            return;

        // JUCE holds this parameter's listener lock while we run, and the audio thread takes
        // that lock to deliver host automation, so never wait here. Another thread can only
        // hold our lock inside clear() (a session loading), which drops any open step and its
        // order anyway; the lock is recursive, so re-entry on this thread still gets in.
        const std::unique_lock<std::recursive_mutex> guard (lock, std::try_to_lock);
        if (! guard.owns_lock())
            return;

        if (applying || ! juce::isPositiveAndBelow (index, static_cast<int> (ordered.size())) || ! isOpen())
            return;

        auto& seen = ordered[static_cast<std::size_t> (index)];
        if (seen == 0)
        {
            seen = 1;
            order.push_back (index);
        }
    }

    void UndoHistory::parameterGestureChanged (int index, bool starting)
    {
        // Gestures come from this plug-in's own interface, on the message thread.
        if (! juce::MessageManager::existsAndIsCurrentThread())
            return;

        const std::lock_guard<std::recursive_mutex> guard (lock);
        if (applying || ! juce::isPositiveAndBelow (index, static_cast<int> (gesturing.size())))
            return;

        auto& open = gesturing[static_cast<std::size_t> (index)];
        if (starting)
        {
            if (open == 0)
            {
                opening();
                open = 1;
            }
        }
        else if (open != 0)
        {
            open = 0;
            commitIfClosed();
        }
    }

    void UndoHistory::endOpenGestures()
    {
        const std::lock_guard<std::recursive_mutex> guard (lock);
        const auto& parameters = processor.getParameters();
        for (int i = 0; i < parameters.size() && i < static_cast<int> (gesturing.size()); ++i)
            if (gesturing[static_cast<std::size_t> (i)] != 0)
                parameters[i]->endChangeGesture();   // back here through the listener
    }

    void UndoHistory::clear()
    {
        const std::lock_guard<std::recursive_mutex> guard (lock);
        std::fill (gesturing.begin(), gesturing.end(), 0);
        scopes = 0;
        forgetOrder();
        undoExtras.clear();
        redoExtras.clear();
        manager.clearUndoHistory();
    }
} // namespace unfurl
