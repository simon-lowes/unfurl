#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace unfurl
{
    /** Unfurl's own look: warm off-white on deep slate, a copper accent for what you set and
        a sea-green for what Unfurl does. */
    namespace colours
    {
        inline const juce::Colour background { 0xff15181e };
        inline const juce::Colour panel { 0xff1d2129 };
        inline const juce::Colour outline { 0xff2c323d };
        inline const juce::Colour text { 0xffe9e4d8 };
        inline const juce::Colour dimText { 0xff8d93a0 };
        inline const juce::Colour accent { 0xffe0915a };   // copper: the target and controls
        inline const juce::Colour gain { 0xff5cc7a8 };     // sea green: what Unfurl applies
        inline const juce::Colour squash { 0xffd9677a };   // rose: Squash's reduction
        inline const juce::Colour spectrum { 0xff6f7a8f };
    }

    class UnfurlLookAndFeel final : public juce::LookAndFeel_V4
    {
    public:
        UnfurlLookAndFeel();

        void drawRotarySlider (juce::Graphics&, int x, int y, int width, int height, float sliderPos,
                               float startAngle, float endAngle, juce::Slider&) override;

        void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool highlighted, bool down) override;

        juce::Font getComboBoxFont (juce::ComboBox&) override { return juce::FontOptions (13.0f); }
        juce::Font getTextButtonFont (juce::TextButton&, int) override { return juce::FontOptions (13.0f); }
        juce::Font getLabelFont (juce::Label&) override { return juce::FontOptions (12.5f); }
    };
} // namespace unfurl
