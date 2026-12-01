#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace unfurl
{
    /** Factory presets, user presets as files, and the A/B comparison. Message thread only. */
    class PresetManager
    {
    public:
        struct FactoryPreset
        {
            const char* name;
            std::vector<std::pair<const char*, float>> values;   // parameter id, value (anything else at its default)
        };

        explicit PresetManager (juce::AudioProcessorValueTreeState& state);

        static const std::vector<FactoryPreset>& factoryPresets();

        int numFactoryPresets() const noexcept { return static_cast<int> (factoryPresets().size()); }
        void loadFactoryPreset (int index);
        int currentFactoryPreset() const noexcept { return current; }

        /** User presets: an XML file of the parameter state. */
        static juce::File userPresetFolder();
        static constexpr const char* fileExtension = ".unfurlpreset";
        bool saveUserPreset (const juce::File& file) const;
        bool loadUserPreset (const juce::File& file);
        juce::Array<juce::File> userPresets() const;

        /** A/B: two states to flip between. The current settings belong to the active slot. */
        enum class Slot { a, b };
        Slot activeSlot() const noexcept { return slot; }
        void selectSlot (Slot newSlot);
        void copyActiveToOther();

        const juce::String& currentName() const noexcept { return name; }

        /** The inactive slot's settings, for saving with the session, and putting them back. */
        juce::ValueTree otherSlotState() const { return other; }
        void restoreSlots (Slot active, const juce::ValueTree& otherState);

    private:
        void applyValues (const std::vector<std::pair<const char*, float>>& values);
        void replaceState (const juce::ValueTree& tree);

        juce::AudioProcessorValueTreeState& state;
        juce::ValueTree other;   // the inactive A/B slot's state
        Slot slot = Slot::a;
        int current = 0;
        juce::String name { "Default" };
    };
} // namespace unfurl
