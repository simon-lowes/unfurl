#pragma once

#include "LookAndFeel.h"
#include "SpectrumDisplay.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

namespace unfurl
{
    class UnfurlProcessor;

    /** Unfurl's interface: presets, A/B and undo along the top; the live display with the
        target handles; the controls beneath. Resizable. */
    class UnfurlEditor final : public juce::AudioProcessorEditor, public juce::FileDragAndDropTarget, private juce::Timer
    {
    public:
        explicit UnfurlEditor (UnfurlProcessor&);
        ~UnfurlEditor() override;

        void paint (juce::Graphics&) override;
        void paintOverChildren (juce::Graphics&) override;
        void resized() override;
        bool keyPressed (const juce::KeyPress&) override;

        static constexpr int defaultWidth = 960, defaultHeight = 600;
        static constexpr int minWidth = 760, minHeight = 480, maxWidth = 1800, maxHeight = 1120;

        SpectrumDisplay& display() noexcept { return spectrum; }

        /** A labelled knob (public so tests can find and turn them). */
        struct Knob
        {
            juce::Slider slider { juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow };
            juce::Label label;
            std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
        };

        Knob* knob (const juce::String& parameterId);
        juce::ComboBox& presetBox() noexcept { return presets; }
        juce::TextButton& slotButton (bool b) noexcept { return b ? slotB : slotA; }
        juce::TextButton& autoGainButton() noexcept { return autoGain; }
        juce::TextButton& steadyButton() noexcept { return steady; }
        juce::TextButton& longTermButton() noexcept { return longTerm; }
        juce::TextButton& fullReachButton() noexcept { return fullReach; }
        juce::TextButton& preciseButton() noexcept { return precise; }
        juce::TextButton& bandFitButton() noexcept { return bandFit; }
        juce::TextButton& cleanButton() noexcept { return clean; }
        juce::TextButton& lookAheadButton() noexcept { return lookAhead; }
        juce::TextButton& sidechainButton() noexcept { return sidechain; }
        juce::TextButton& deltaButton() noexcept { return delta; }
        juce::TextButton& captureButton() noexcept { return capture; }
        juce::TextButton& captureFileButton() noexcept { return captureFile; }

        /** Capture from a file: an audio file dropped anywhere on the window, or chosen with
            the File button, becomes the Captured target (UnfurlProcessor::captureFromFile()).
            Several files, or a folder of them, are averaged into one target
            (UnfurlProcessor::captureFromFiles()). */
        bool isInterestedInFileDrag (const juce::StringArray& files) override;
        void fileDragEnter (const juce::StringArray&, int, int) override;
        void fileDragExit (const juce::StringArray&) override;
        void filesDropped (const juce::StringArray& files, int, int) override;
        /** Starts reading file (message thread); false if Unfurl is busy capturing. */
        bool captureFromFile (const juce::File& file);
        /** Starts reading several files, averaged into one target (message thread). */
        bool captureFromFiles (const juce::Array<juce::File>& files);
        juce::TextButton& capturedButton() noexcept { return captured; }
        juce::ComboBox& stereoBox() noexcept { return stereo; }
        juce::ComboBox& qualityBox() noexcept { return quality; }
        juce::ComboBox& targetBox() noexcept { return target; }
        juce::ComboBox& phaseBox() noexcept { return phase; }
        const juce::Label& buildLabel() const noexcept { return build; }
        void refreshPresetBox();
        /** Shows the Target, Drums target and Full mix target parameters in the Target menu
            (the timer calls it): Drums if it is on, else Full mix if that is on, else the
            Target choice. */
        void updateTargetBox();

        /** Long-term on or off, with Full reach, Precise and Band fit along with it: one switch,
            one undo step. The three stay separate host parameters, so a session that set them
            differently keeps playing as it did. */
        void setLongTerm (bool on);

    private:
        void timerCallback() override;
        void addKnob (const char* id, const juce::String& name);
        void updateLinkEnabled (int stereoMode);
        void addChoice (juce::ComboBox& box, juce::Label& label, const char* id, const juce::String& name,
                        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment>& attachment);
        void choosePreset (int itemId);
        void savePreset();
        void stepPreset (int delta);
        void updateSlotButtons();
        void selectCurrentPreset();

        UnfurlProcessor& processor;
        UnfurlLookAndFeel lookAndFeel;
        juce::TooltipWindow tooltips { this, 600 };

        SpectrumDisplay spectrum;
        DisplayFrame frame;

        std::map<juce::String, std::unique_ptr<Knob>> knobs;
        std::vector<juce::String> knobOrder;

        juce::ComboBox presets, speed, quality, stereo, target, phase;
        juce::Label speedLabel, qualityLabel, stereoLabel, targetLabel, phaseLabel;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> speedAttachment, qualityAttachment, stereoAttachment, phaseAttachment;
        // The Target menu is bound by hand: its last two items are the Drums target and Full
        // mix target switches. Choosing an item is one undo step.
        static constexpr int drumsTargetItem = 100, mixTargetItem = 101;
        void chooseTarget (int itemId);
        std::unique_ptr<juce::ParameterAttachment> longTermDisplay;   // Long-term sets four parameters (setLongTerm)
        std::unique_ptr<juce::ParameterAttachment> stereoDisplay; // greys Link out where it does nothing
        juce::TextButton autoGain { "Auto gain" }, delta { "Delta" }, steady { "Steady" }, longTerm { "Long-term" }, fullReach { "Full reach" }, precise { "Precise" }, bandFit { "Fit" }, sidechain { "Sidechain" }, clean { "Clean" }, lookAhead { "Look-ahead" };
        juce::TextButton capture { "Capture" }, captured { "Captured" }, captureFile { "File" };   // before the attachments, which must go first
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> autoGainAttachment, deltaAttachment, steadyAttachment, fullReachAttachment, preciseAttachment, bandFitAttachment, capturedAttachment, sidechainAttachment, cleanAttachment, lookAheadAttachment;
        juce::TextButton previous { "<" }, next { ">" }, save { "Save" };
        void updateCaptureButton();
        void chooseReferenceFile();
        bool fileDragOver = false, awaitingFile = false;
        juce::TextButton slotA { "A" }, slotB { "B" }, copySlot { "A > B" };
        juce::TextButton undoButton { "Undo" }, redoButton { "Redo" };
        std::unique_ptr<juce::FileChooser> chooser;
        juce::Array<juce::File> userFiles;
        juce::Label build;
        int presetChanges = 0;

        static constexpr int userPresetIdOffset = 1000;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UnfurlEditor)
    };
} // namespace unfurl
