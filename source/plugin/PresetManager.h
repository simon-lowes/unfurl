#pragma once

#include "UndoHistory.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>
#include <functional>
#include <mutex>

namespace unfurl
{
    /** Factory presets, user presets as files, and the A/B comparison. Each load or flip is
        one undo step, and reaches the host as a gesture per parameter. Non-audio thread state
        is synchronised so hosts calling getStateInformation()/setStateInformation() off the
        message thread never race with the interface. */
    class PresetManager
    {
    public:
        struct FactoryPreset
        {
            const char* name;
            std::vector<std::pair<const char*, float>> values;   // parameter id, value (anything else at its default,
                                                                 // apart from the settings in keepsSetting())
        };

        PresetManager (juce::AudioProcessorValueTreeState& state, UndoHistory& history);

        static const std::vector<FactoryPreset>& factoryPresets();

        /** The settings a factory preset leaves as they are: how you're listening and working
            (Quality's latency, how Normal and High apply the EQ: Phase, Clean and Look-ahead,
            Stereo, Output level, Auto gain, Delta), not the tone a preset sets. */
        static bool keepsSetting (const juce::String& parameterId);

        int numFactoryPresets() const noexcept { return static_cast<int> (factoryPresets().size()); }
        void loadFactoryPreset (int index);
        int currentFactoryPreset() const;

        /** User presets: an XML file of the parameter state. */
        static juce::File userPresetFolder();
        static constexpr const char* fileExtension = ".unfurlpreset";
        bool saveUserPreset (const juce::File& file) const;
        bool loadUserPreset (const juce::File& file);
        juce::Array<juce::File> userPresets() const;

        /** A/B: two states to flip between. The current settings belong to the active slot. */
        enum class Slot { a, b };
        Slot activeSlot() const;
        void selectSlot (Slot newSlot);
        void copyActiveToOther();

        juce::String currentName() const;

        /** The inactive slot's settings, for saving with the session, and putting them back. */
        juce::ValueTree otherSlotState() const;
        void restoreSlots (Slot active, const juce::ValueTree& otherState);

        /** The preset last loaded, as saved with the session, and putting it back. */
        void restoreCurrent (int factoryIndex, const juce::String& presetName);

        struct StateSnapshot
        {
            Slot slot = Slot::a;
            int factoryIndex = 0;
            juce::String name;
            juce::ValueTree other;
        };

        StateSnapshot snapshotState() const;

        /** Something outside the preset manager changed the settings (a host loading a
            session or choosing a program), so the interface knows to catch up. */
        int changeCount() const noexcept { return changes.load (std::memory_order_acquire); }
        void noteExternalChange() noexcept { changes.fetch_add (1, std::memory_order_acq_rel); }
    private:
        void applyValues (const std::vector<std::pair<const char*, float>>& values);
        void replaceState (const juce::ValueTree& tree);
        static void set (juce::RangedAudioParameter& parameter, float normalised);
        std::function<void()> restorer (int index, const juce::String& presetName);   // puts the preset name back

        juce::AudioProcessorValueTreeState& state;
        UndoHistory& history;
        std::atomic<int> changes { 0 };
        mutable std::mutex lock;
        juce::ValueTree other;   // the inactive A/B slot's state
        Slot slot = Slot::a;
        int current = 0;
        juce::String name { "Default" };
    };
} // namespace unfurl
