#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace unfurl
{
    UnfurlEditor::UnfurlEditor (UnfurlProcessor& p)
        : AudioProcessorEditor (p), processor (p), spectrum (p.state())
    {
        setLookAndFeel (&lookAndFeel);

        addAndMakeVisible (spectrum);
        spectrum.setTooltip ("Grey: your audio's balance. Copper: the target (drag the dots to shape it). Green: the gain Unfurl applies; rose: Squash.");

        addKnob (ids::amount, "Amount");
        addKnob (ids::squash, "Squash");
        addKnob (ids::squashCharacter, "Character");
        addKnob (ids::colour, "Colour");
        addKnob (ids::speedFine, "Fine");
        addKnob (ids::mix, "Mix");
        addKnob (ids::output, "Output");

        knob (ids::amount)->slider.setTooltip ("How far towards the target your audio is pushed. 0 leaves it untouched.");
        knob (ids::squash)->slider.setTooltip ("Most Squash may take off a band that jumps above its recent level.");
        knob (ids::squashCharacter)->slider.setTooltip ("Squash's response, from gentle to firm.");
        knob (ids::colour)->slider.setTooltip ("Warm, band-weighted saturation, level-matched.");
        knob (ids::speedFine)->slider.setTooltip ("Fine control of the analysis speed.");

        addChoice (speed, speedLabel, ids::speed, "Speed", speedAttachment);
        addChoice (quality, qualityLabel, ids::quality, "Quality", qualityAttachment);
        quality.setTooltip ("Low latency: no delay, filters. Normal and High: spectral, with latency and finer resolution.");

        addAndMakeVisible (presets);
        presets.setTextWhenNothingSelected ("Presets");
        presets.onChange = [this] { choosePreset (presets.getSelectedId()); };
        refreshPresetBox();

        for (auto* b : { &previous, &next, &save, &slotA, &slotB, &copySlot, &undoButton, &redoButton })
            addAndMakeVisible (*b);

        previous.onClick = [this] { stepPreset (-1); };
        next.onClick = [this] { stepPreset (1); };
        save.onClick = [this] { savePreset(); };
        save.setTooltip ("Save these settings as a preset.");

        slotA.setClickingTogglesState (false);
        slotB.setClickingTogglesState (false);
        slotA.onClick = [this] { processor.presetManager().selectSlot (PresetManager::Slot::a); updateSlotButtons(); };
        slotB.onClick = [this] { processor.presetManager().selectSlot (PresetManager::Slot::b); updateSlotButtons(); };
        copySlot.onClick = [this] { processor.presetManager().copyActiveToOther(); };
        updateSlotButtons();

        undoButton.onClick = [this] { processor.undoManager().undo(); };
        redoButton.onClick = [this] { processor.undoManager().redo(); };

        setResizable (true, true);
        setResizeLimits (minWidth, minHeight, maxWidth, maxHeight);
        setSize (defaultWidth, defaultHeight);
        setWantsKeyboardFocus (true);

        startTimerHz (30);
    }

    UnfurlEditor::~UnfurlEditor()
    {
        stopTimer();
        setLookAndFeel (nullptr);
    }

    void UnfurlEditor::addKnob (const char* id, const juce::String& name)
    {
        auto k = std::make_unique<Knob>();
        k->slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 80, 18);
        k->slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        k->slider.setDoubleClickReturnValue (true, static_cast<double> (processor.state().getParameter (id)->convertFrom0to1 (
                                                     processor.state().getParameter (id)->getDefaultValue())));
        k->slider.onDragStart = [this] { processor.undoManager().beginNewTransaction(); };
        k->label.setText (name, juce::dontSendNotification);
        k->label.setJustificationType (juce::Justification::centred);
        k->label.setColour (juce::Label::textColourId, colours::dimText);
        k->attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (processor.state(), id, k->slider);
        addAndMakeVisible (k->slider);
        addAndMakeVisible (k->label);
        knobOrder.push_back (id);
        knobs[id] = std::move (k);
    }

    void UnfurlEditor::addChoice (juce::ComboBox& box, juce::Label& label, const char* id, const juce::String& name,
                                  std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment>& attachment)
    {
        if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (processor.state().getParameter (id)))
            box.addItemList (choice->choices, 1);

        attachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (processor.state(), id, box);
        label.setText (name, juce::dontSendNotification);
        label.setJustificationType (juce::Justification::centred);
        label.setColour (juce::Label::textColourId, colours::dimText);
        addAndMakeVisible (box);
        addAndMakeVisible (label);
    }

    UnfurlEditor::Knob* UnfurlEditor::knob (const juce::String& parameterId)
    {
        const auto it = knobs.find (parameterId);
        return it != knobs.end() ? it->second.get() : nullptr;
    }

    void UnfurlEditor::refreshPresetBox()
    {
        presets.clear (juce::dontSendNotification);
        auto& pm = processor.presetManager();

        for (int i = 0; i < pm.numFactoryPresets(); ++i)
            presets.addItem (PresetManager::factoryPresets()[static_cast<std::size_t> (i)].name, i + 1);

        userFiles = pm.userPresets();
        if (! userFiles.isEmpty())
        {
            presets.addSeparator();
            presets.addSectionHeading ("Your presets");
            for (int i = 0; i < userFiles.size(); ++i)
                presets.addItem (userFiles[i].getFileNameWithoutExtension(), userPresetIdOffset + i);
        }

        if (pm.currentFactoryPreset() >= 0)
            presets.setSelectedId (pm.currentFactoryPreset() + 1, juce::dontSendNotification);
        else
            presets.setText (pm.currentName(), juce::dontSendNotification);
    }

    void UnfurlEditor::choosePreset (int itemId)
    {
        if (itemId <= 0)
            return;

        processor.undoManager().beginNewTransaction();

        if (itemId >= userPresetIdOffset)
        {
            const auto index = itemId - userPresetIdOffset;
            if (juce::isPositiveAndBelow (index, userFiles.size()))
                processor.presetManager().loadUserPreset (userFiles[index]);
        }
        else
        {
            processor.presetManager().loadFactoryPreset (itemId - 1);
        }
    }

    void UnfurlEditor::stepPreset (int delta)
    {
        const auto count = processor.presetManager().numFactoryPresets();
        const auto current = juce::jmax (0, processor.presetManager().currentFactoryPreset());
        presets.setSelectedId ((current + delta + count) % count + 1, juce::sendNotificationSync);
    }

    void UnfurlEditor::savePreset()
    {
        const auto folder = PresetManager::userPresetFolder();
        folder.createDirectory();
        chooser = std::make_unique<juce::FileChooser> ("Save preset", folder.getChildFile ("My preset").withFileExtension (PresetManager::fileExtension),
                                                       juce::String ("*") + PresetManager::fileExtension);
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::warnAboutOverwriting,
                              [this] (const juce::FileChooser& fc) {
                                  const auto file = fc.getResult();
                                  if (file != juce::File())
                                  {
                                      processor.presetManager().saveUserPreset (file.withFileExtension (PresetManager::fileExtension));
                                      refreshPresetBox();
                                  }
                              });
    }

    void UnfurlEditor::updateSlotButtons()
    {
        const auto b = processor.presetManager().activeSlot() == PresetManager::Slot::b;
        slotA.setToggleState (! b, juce::dontSendNotification);
        slotB.setToggleState (b, juce::dontSendNotification);
        copySlot.setButtonText (b ? "B > A" : "A > B");
        copySlot.setTooltip (b ? "Copy B's settings to A" : "Copy A's settings to B");
    }

    void UnfurlEditor::timerCallback()
    {
        if (processor.readDisplay (frame))
            spectrum.setFrame (frame);

        undoButton.setEnabled (processor.undoManager().canUndo());
        redoButton.setEnabled (processor.undoManager().canRedo());
    }

    bool UnfurlEditor::keyPressed (const juce::KeyPress& key)
    {
        const auto command = key.getModifiers().isCommandDown();
        if (command && key.getKeyCode() == 'Z')
        {
            key.getModifiers().isShiftDown() ? processor.undoManager().redo() : processor.undoManager().undo();
            return true;
        }
        if (command && key.getKeyCode() == 'Y')
        {
            processor.undoManager().redo();
            return true;
        }
        return false;
    }

    void UnfurlEditor::paint (juce::Graphics& g)
    {
        g.fillAll (colours::background);
        g.setColour (colours::text);
        g.setFont (juce::FontOptions (22.0f, juce::Font::bold));
        g.drawText ("Unfurl", juce::Rectangle<int> (16, 0, 120, 48), juce::Justification::centredLeft);
    }

    void UnfurlEditor::resized()
    {
        auto area = getLocalBounds().reduced (12, 0);

        // Top bar.
        auto top = area.removeFromTop (48).reduced (0, 10);
        top.removeFromLeft (110);
        presets.setBounds (top.removeFromLeft (220));
        top.removeFromLeft (4);
        previous.setBounds (top.removeFromLeft (28));
        top.removeFromLeft (2);
        next.setBounds (top.removeFromLeft (28));
        top.removeFromLeft (6);
        save.setBounds (top.removeFromLeft (52));

        redoButton.setBounds (top.removeFromRight (54));
        top.removeFromRight (4);
        undoButton.setBounds (top.removeFromRight (54));
        top.removeFromRight (16);
        copySlot.setBounds (top.removeFromRight (56));
        top.removeFromRight (4);
        slotB.setBounds (top.removeFromRight (30));
        top.removeFromRight (2);
        slotA.setBounds (top.removeFromRight (30));

        // Controls along the bottom, clear of the resize corner.
        area.removeFromBottom (14);
        auto controls = area.removeFromBottom (juce::jlimit (130, 190, getHeight() / 4)).reduced (0, 4);
        area.removeFromBottom (4);
        spectrum.setBounds (area.reduced (0, 2));

        const auto choiceWidth = 112;
        auto choices = controls.removeFromRight (choiceWidth);
        const auto choiceHeight = choices.getHeight() / 2;
        for (auto [box, label] : { std::pair { &quality, &qualityLabel }, std::pair { &speed, &speedLabel } })
        {
            auto cell = choices.removeFromTop (choiceHeight).reduced (4, 6);
            label->setBounds (cell.removeFromTop (16));
            box->setBounds (cell.removeFromTop (26));
        }

        const auto amountWidth = juce::roundToInt (controls.getHeight() * 1.1f);
        const auto others = static_cast<int> (knobOrder.size()) - 1;
        const auto cellWidth = (controls.getWidth() - amountWidth) / juce::jmax (1, others);

        for (const auto& id : knobOrder)
        {
            auto* k = knobs[id].get();
            auto cell = controls.removeFromLeft (id == ids::amount ? amountWidth : cellWidth).reduced (4, 0);
            k->label.setBounds (cell.removeFromTop (16));
            k->slider.setBounds (cell);
        }
    }
} // namespace unfurl
