#include "PresetManager.h"
#include "Parameters.h"

namespace unfurl
{
    PresetManager::PresetManager (juce::AudioProcessorValueTreeState& s, UndoHistory& h)
        : state (s), history (h)
    {
    }

    bool PresetManager::keepsSetting (const juce::String& id)
    {
        return id == ids::quality || id == ids::phase || id == ids::clean || id == ids::lookAhead || id == ids::stereo || id == ids::output || id == ids::autoGain || id == ids::delta;
    }

    void PresetManager::set (juce::RangedAudioParameter& parameter, float normalised)
    {
        if (juce::exactlyEqual (parameter.getValue(), normalised))
            return;

        parameter.beginChangeGesture();
        parameter.setValueNotifyingHost (normalised);
        parameter.endChangeGesture();
    }

    const std::vector<PresetManager::FactoryPreset>& PresetManager::factoryPresets()
    {
        // Starting points of our own, by ear and by the behaviour tests; tuned further in M8.
        static const std::vector<FactoryPreset> presets {
            { "Default", {} },
            { "Gentle polish", { { ids::amount, 0.3f } } },
            { "Vocal presence", { { ids::amount, 0.55f }, { ids::presence, 2.5f }, { ids::body, -1.0f }, { ids::squash, 3.0f } } },
            { "Drum control", { { ids::amount, 0.4f }, { ids::squash, 6.0f }, { ids::squashCharacter, 0.7f }, { ids::colour, 0.2f } } },
            { "Bass tamer", { { ids::amount, 0.5f }, { ids::weight, -2.0f }, { ids::body, -1.5f }, { ids::speed, 2.0f } } },
            { "Mix bus warmth", { { ids::amount, 0.35f }, { ids::colour, 0.3f }, { ids::speed, 2.0f } } },
            { "Bright and airy", { { ids::amount, 0.5f }, { ids::air, 4.0f }, { ids::presence, 1.5f } } },
            { "Dark and warm", { { ids::amount, 0.5f }, { ids::air, -3.0f }, { ids::weight, 1.5f }, { ids::colour, 0.4f } } },
            { "Harshness control", { { ids::amount, 0.3f }, { ids::presence, -2.0f }, { ids::squash, 5.0f }, { ids::squashCharacter, 0.4f } } },
        };
        return presets;
    }

    void PresetManager::applyValues (const std::vector<std::pair<const char*, float>>& values)
    {
        for (auto* p : state.processor.getParameters())
        {
            auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p);
            if (ranged == nullptr || keepsSetting (ranged->getParameterID()))
                continue;

            auto normalised = ranged->getDefaultValue();
            for (const auto& [id, value] : values)
                if (ranged->getParameterID() == id)
                    normalised = ranged->convertTo0to1 (value);

            set (*ranged, normalised);
        }
    }

    int PresetManager::currentFactoryPreset() const
    {
        const std::lock_guard<std::mutex> guard (lock);
        return current;
    }

    PresetManager::Slot PresetManager::activeSlot() const
    {
        const std::lock_guard<std::mutex> guard (lock);
        return slot;
    }

    juce::String PresetManager::currentName() const
    {
        const std::lock_guard<std::mutex> guard (lock);
        return name;
    }

    juce::ValueTree PresetManager::otherSlotState() const
    {
        const std::lock_guard<std::mutex> guard (lock);
        return other.isValid() ? other.createCopy() : juce::ValueTree();
    }

    PresetManager::StateSnapshot PresetManager::snapshotState() const
    {
        const std::lock_guard<std::mutex> guard (lock);
        return { slot, current, name, other.isValid() ? other.createCopy() : juce::ValueTree() };
    }

    void PresetManager::loadFactoryPreset (int index)
    {
        const auto& presets = factoryPresets();
        if (index < 0 || index >= static_cast<int> (presets.size()))
            return;

        int oldCurrent = 0;
        juce::String oldName;
        {
            const std::lock_guard<std::mutex> guard (lock);
            oldCurrent = current;
            oldName = name;
        }

        const juce::String newName (presets[static_cast<std::size_t> (index)].name);
        const UndoHistory::Scope step (history, restorer (oldCurrent, oldName), restorer (index, newName));
        applyValues (presets[static_cast<std::size_t> (index)].values);

        {
            const std::lock_guard<std::mutex> guard (lock);
            current = index;
            name = newName;
        }
    }

    juce::File PresetManager::userPresetFolder()
    {
        return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Unfurl").getChildFile ("Presets");
    }

    bool PresetManager::saveUserPreset (const juce::File& file) const
    {
        auto copy = state.copyState();
        if (auto xml = copy.createXml())
        {
            file.getParentDirectory().createDirectory();
            return xml->writeTo (file);
        }
        return false;
    }

    void PresetManager::replaceState (const juce::ValueTree& tree)
    {
        // Through the parameters, so the host hears every change.
        for (auto* p : state.processor.getParameters())
        {
            auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p);
            if (ranged == nullptr)
                continue;

            set (*ranged, normalisedFromTree (*ranged, tree));
        }
    }

    bool PresetManager::loadUserPreset (const juce::File& file)
    {
        const auto xml = juce::XmlDocument::parse (file);
        if (xml == nullptr || ! xml->hasTagName (state.state.getType()))
            return false;

        int oldCurrent = 0;
        juce::String oldName;
        {
            const std::lock_guard<std::mutex> guard (lock);
            oldCurrent = current;
            oldName = name;
        }

        const auto newName = file.getFileNameWithoutExtension();
        const UndoHistory::Scope step (history, restorer (oldCurrent, oldName), restorer (-1, newName));
        replaceState (juce::ValueTree::fromXml (*xml));

        {
            const std::lock_guard<std::mutex> guard (lock);
            current = -1;
            name = newName;
        }
        return true;
    }

    juce::Array<juce::File> PresetManager::userPresets() const
    {
        auto files = userPresetFolder().findChildFiles (juce::File::findFiles, false, juce::String ("*") + fileExtension);
        files.sort();
        return files;
    }

    void PresetManager::selectSlot (Slot newSlot)
    {
        Slot oldSlot = Slot::a;
        juce::ValueTree oldOther;
        {
            const std::lock_guard<std::mutex> guard (lock);
            if (newSlot == slot)
                return;
            oldSlot = slot;
            oldOther = other.isValid() ? other.createCopy() : juce::ValueTree();
        }

        // One undo step, which puts the slots back as well as the values.
        const auto leaving = state.copyState();
        const UndoHistory::Scope step (history,
                                       [this, oldSlot, oldOther]
                                       {
                                           {
                                               const std::lock_guard<std::mutex> guard (lock);
                                               slot = oldSlot;
                                               other = oldOther.isValid() ? oldOther.createCopy() : juce::ValueTree();
                                           }
                                           noteExternalChange();
                                       },
                                       [this, newSlot, leaving]
                                       {
                                           {
                                               const std::lock_guard<std::mutex> guard (lock);
                                               slot = newSlot;
                                               other = leaving.isValid() ? leaving.createCopy() : juce::ValueTree();
                                           }
                                           noteExternalChange();
                                       });

        if (oldOther.isValid())
            replaceState (oldOther);

        {
            const std::lock_guard<std::mutex> guard (lock);
            other = leaving;
            slot = newSlot;
        }
    }

    void PresetManager::restoreSlots (Slot active, const juce::ValueTree& otherState)
    {
        const std::lock_guard<std::mutex> guard (lock);
        slot = active;
        other = otherState.isValid() ? otherState.createCopy() : juce::ValueTree();
    }

    std::function<void()> PresetManager::restorer (int index, const juce::String& presetName)
    {
        return [this, index, presetName]
        {
            {
                const std::lock_guard<std::mutex> guard (lock);
                current = index;
                name = presetName;
            }
            noteExternalChange();
        };
    }

    void PresetManager::restoreCurrent (int factoryIndex, const juce::String& presetName)
    {
        const std::lock_guard<std::mutex> guard (lock);
        current = juce::isPositiveAndBelow (factoryIndex, numFactoryPresets()) ? factoryIndex : -1;
        name = presetName.isNotEmpty() ? presetName : (current >= 0 ? juce::String (factoryPresets()[static_cast<std::size_t> (current)].name) : juce::String ("Default"));
    }

    void PresetManager::copyActiveToOther()
    {
        const auto copy = state.copyState();
        const std::lock_guard<std::mutex> guard (lock);
        other = copy;
    }
} // namespace unfurl
