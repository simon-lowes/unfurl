#include "UndoHistory.h"

namespace unfurl
{
    struct UndoHistory::Step final : juce::UndoableAction
    {
        Step (UndoHistory& h, std::vector<Change> c)
            : history (h), changes (std::move (c))
        {
        }

        bool perform() override
        {
            // The first time, the values are already there.
            if (! done)
                done = true;
            else
                history.apply (changes, false);
            return true;
        }

        bool undo() override
        {
            history.apply (changes, true);
            return true;
        }

        UndoHistory& history;
        std::vector<Change> changes;
        bool done = false;
    };

    UndoHistory::UndoHistory (juce::AudioProcessor& p)
        : processor (p)
    {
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

    void UndoHistory::begin()
    {
        if (applying)
            return;

        if (open++ == 0)
            before = snapshot();
    }

    void UndoHistory::end()
    {
        if (applying || open == 0 || --open > 0)
            return;

        // Only the parameters this step changed, so undoing it leaves the rest (automation's
        // values, say) as they are.
        const auto after = snapshot();
        std::vector<Change> changes;
        for (std::size_t i = 0; i < after.size() && i < before.size(); ++i)
            if (! juce::exactlyEqual (before[i], after[i]))
                changes.push_back ({ static_cast<int> (i), before[i], after[i] });

        if (changes.empty())
            return;

        manager.beginNewTransaction();
        manager.perform (new Step (*this, std::move (changes)));
    }

    void UndoHistory::parameterGestureChanged (int, bool starting)
    {
        // Gestures come from this plug-in's own interface, on the message thread.
        if (! juce::MessageManager::existsAndIsCurrentThread())
            return;

        starting ? begin() : end();
    }
} // namespace unfurl
