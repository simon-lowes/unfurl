#include "PresetManager.h"
#include "Parameters.h"

namespace unfurl
{
    PresetManager::PresetManager (juce::AudioProcessorValueTreeState& s)
        : state (s)
    {
    }

    const std::vector<PresetManager::FactoryPreset>& PresetManager::factoryPresets()
    {
        // Starting points of our own, by ear and by the behaviour tests; tuned further in M8.
        static const std::vector<FactoryPreset> presets {
            { "Default", {} },
            { "Gentle polish", { { ids::amount, 0.3f } } },
            { "Vocal presence", { { ids::amount, 0.55f }, { ids::presence, 2.5f }, { ids::body, -1.0f }, { ids::squash, 3.0f } } },
            { "Drum glue", { { ids::amount, 0.4f }, { ids::squash, 6.0f }, { ids::squashCharacter, 0.7f }, { ids::colour, 0.2f } } },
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
            if (ranged == nullptr)
                continue;

            auto normalised = ranged->getDefaultValue();
            for (const auto& [id, value] : values)
                if (ranged->getParameterID() == id)
                    normalised = ranged->convertTo0to1 (value);

            ranged->setValueNotifyingHost (normalised);
        }
    }

    void PresetManager::loadFactoryPreset (int index)
    {
        const auto& presets = factoryPresets();
        if (index < 0 || index >= static_cast<int> (presets.size()))
            return;

        applyValues (presets[static_cast<std::size_t> (index)].values);
        current = index;
        name = presets[static_cast<std::size_t> (index)].name;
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

            auto normalised = ranged->getDefaultValue();
            const auto child = tree.getChildWithProperty ("id", ranged->getParameterID());
            if (child.isValid() && child.hasProperty ("value"))
                normalised = ranged->convertTo0to1 (static_cast<float> (child.getProperty ("value")));

            ranged->setValueNotifyingHost (normalised);
        }
    }

    bool PresetManager::loadUserPreset (const juce::File& file)
    {
        const auto xml = juce::XmlDocument::parse (file);
        if (xml == nullptr || ! xml->hasTagName (state.state.getType()))
            return false;

        replaceState (juce::ValueTree::fromXml (*xml));
        current = -1;
        name = file.getFileNameWithoutExtension();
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
        if (newSlot == slot)
            return;

        const auto leaving = state.copyState();

        if (other.isValid())
            replaceState (other);

        other = leaving;
        slot = newSlot;
    }

    void PresetManager::restoreSlots (Slot active, const juce::ValueTree& otherState)
    {
        slot = active;
        other = otherState.isValid() ? otherState.createCopy() : juce::ValueTree();
    }

    void PresetManager::copyActiveToOther()
    {
        other = state.copyState();
    }
} // namespace unfurl
