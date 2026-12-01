#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>

namespace unfurl
{
    class UnfurlProcessor;

    class UnfurlEditor final : public juce::AudioProcessorEditor
    {
    public:
        explicit UnfurlEditor (UnfurlProcessor&);
        ~UnfurlEditor() override;

        void paint (juce::Graphics&) override;
        void resized() override;

    private:
        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UnfurlEditor)
    };
} // namespace unfurl
