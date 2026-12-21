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
        gesturing.assign (static_cast<std::size_t> (processor.getParameters().size()), 0);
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

        for (const auto& change : changes)
        {
            auto* parameter = parameters[change.index];
            const auto value = backwards ? change.from : change.to;
            if (parameter == nullptr || juce::exactlyEqual (parameter->getValue(), value))
                continue;

            parameter->beginChangeGesture();
            parameter->setValueNotifyingHost (value);
            parameter->endChangeGesture();
        }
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
            undoExtras.clear();
            redoExtras.clear();
        }
    }

    void UndoHistory::commitIfClosed()
    {
        if (isOpen())
            return;

        // Only the parameters this step changed, so undoing it leaves the rest (automation's
        // values, say) as they are.
        const auto after = snapshot();
        std::vector<Change> changes;
        for (std::size_t i = 0; i < after.size() && i < before.size(); ++i)
            if (! juce::exactlyEqual (before[i], after[i]))
                changes.push_back ({ static_cast<int> (i), before[i], after[i] });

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
        undoExtras.clear();
        redoExtras.clear();
        manager.clearUndoHistory();
    }
} // namespace unfurl
