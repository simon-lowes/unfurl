#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace unfurl
{
    UnfurlEditor::UnfurlEditor (UnfurlProcessor& p)
        : AudioProcessorEditor (p)
    {
        setSize (720, 420);
    }

    UnfurlEditor::~UnfurlEditor() = default;

    void UnfurlEditor::paint (juce::Graphics& g)
    {
        g.fillAll (juce::Colour (0xff16181d));
        g.setColour (juce::Colour (0xffe8e2d4));
        g.setFont (juce::FontOptions (28.0f));
        g.drawText ("Unfurl", getLocalBounds(), juce::Justification::centred);
    }

    void UnfurlEditor::resized()
    {
    }
} // namespace unfurl
