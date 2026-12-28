#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace unfurl
{
    UnfurlEditor::UnfurlEditor (UnfurlProcessor& p)
        : AudioProcessorEditor (p), processor (p), spectrum (p.state(), [&p] { return p.capturedTargetText(); })
    {
        setLookAndFeel (&lookAndFeel);

        addAndMakeVisible (spectrum);
        spectrum.setTooltip ("Grey: your audio's balance. Copper: the target (drag the dots to shape it). Green: the gain Unfurl applies; rose: Squash.");

        addKnob (ids::amount, "Amount");
        addKnob (ids::squash, "Squash");
        addKnob (ids::squashCharacter, "Character");
        addKnob (ids::colour, "Colour");
        addKnob (ids::speedFine, "Fine");
        addKnob (ids::focusLow, "Focus low");
        addKnob (ids::focusHigh, "Focus high");
        addKnob (ids::mix, "Mix");
        addKnob (ids::output, "Output");

        knob (ids::amount)->slider.setTooltip ("How far towards the target your audio is pushed. 0 leaves it untouched.");
        knob (ids::squash)->slider.setTooltip ("The most Squash may turn a band down when it jumps above its recent level. Off at 0.");
        knob (ids::squashCharacter)->slider.setTooltip ("Squash's response, from gentle to firm.");
        knob (ids::colour)->slider.setTooltip ("Warm, band-weighted saturation, level-matched.");
        knob (ids::speedFine)->slider.setTooltip ("Nudges Speed: + faster, - slower.");

        addChoice (speed, speedLabel, ids::speed, "Speed", speedAttachment);
        addChoice (quality, qualityLabel, ids::quality, "Quality", qualityAttachment);
        addChoice (stereo, stereoLabel, ids::stereo, "Stereo", stereoAttachment);
        // Stereo link sits beside the Stereo choice, not in the row of knobs.
        addKnob (ids::stereoLink, "Link");
        knobOrder.pop_back();
        {
            auto& link = knob (ids::stereoLink)->slider;
            link.setSliderStyle (juce::Slider::LinearBar);
            link.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 0, 0);
            link.setTooltip ("Left/Right and Mid/Side: how far the two channels share their EQ. 0 %: each its own (as before); "
                             "100 %: the same EQ on both, so the image can't lean. Linked, Mid only and Side only ignore it.");
        }
        stereoDisplay = std::make_unique<juce::ParameterAttachment> (*processor.state().getParameter (ids::stereo),
                                                                     [this] (float mode) { updateLinkEnabled (juce::roundToInt (mode)); });
        stereoDisplay->sendInitialUpdate();
        // The Target menu shows the Target choice and the Drums target and Full mix target
        // switches as one list: Drums and Full mix are separate parameters so the Target
        // parameter's steps stay as they were.
        if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (processor.state().getParameter (ids::targetProfile)))
            target.addItemList (choice->choices, 1);
        target.addItem ("Drums", drumsTargetItem);
        target.addItem ("Full mix", mixTargetItem);
        target.onChange = [this] { chooseTarget (target.getSelectedId()); };
        updateTargetBox();
        targetLabel.setText ("Target", juce::dontSendNotification);
        targetLabel.setColour (juce::Label::textColourId, colours::dimText);
        addAndMakeVisible (target);
        addAndMakeVisible (targetLabel);
        targetLabel.setJustificationType (juce::Justification::centredRight);
        target.setTooltip ("The balance Amount aims for. Universal: any source or a mix (as before). "
                           "Vocal: no low rumble, a darker top. Bass: the top rolls away above the bass's range. "
                           "Drums: no rumble below the kick, a touch less low-mid, a brighter top for the cymbals. "
                           "Full mix: the average balance of thousands of released songs, from a published study, "
                           "darker at the top and leaner below 90 Hz than Universal, for full mixes and masters. "
                           "Not used while Captured is on.");
        addAndMakeVisible (capture);
        capture.setTooltip ("Learn a target from a reference: click, play a track or a part that already sounds right "
                            "(a second or more; you hear it unchanged), then click again. Its balance becomes the "
                            "Captured target, kept with the session.");
        capture.onClick = [this]
        {
            processor.setCapturing (! processor.isCapturing());
            updateCaptureButton();
        };
        addAndMakeVisible (captureFile);
        captureFile.setTooltip ("Capture from a file: choose a reference track on disk (WAV, AIFF, FLAC, Ogg or MP3; AAC too on macOS "
                                "and Windows) and its balance becomes the Captured target, as if you had played it through Capture. "
                                "Choose several, or drop several or a folder, and their balances are averaged into one target, "
                                "each track counting the same. You can also drop a file anywhere on Unfurl. Kept with the session.");
        captureFile.onClick = [this] { chooseReferenceFile(); };
        updateCaptureButton();
        addChoice (phase, phaseLabel, ids::phase, "Phase", phaseAttachment);
        phaseLabel.setJustificationType (juce::Justification::centredRight);
        phase.setTooltip ("How Normal and High apply their EQ. Linear: no phase shift, but a little ringing just before "
                          "a sharp hit (as before). Minimum: no ringing before a hit, a small phase shift instead. "
                          "Low latency is always minimum phase.");
        stereo.setTooltip ("Linked: one set of gains for both channels. Left/Right, Mid/Side: each shaped on its own. Mid or Side only: the other passes through.");
        knob (ids::focusLow)->slider.setTooltip ("Unfurl leaves everything below this alone.");
        knob (ids::focusHigh)->slider.setTooltip ("Unfurl leaves everything above this alone.");

        for (auto [button, id, tip] : { std::tuple { &autoGain, ids::autoGain, "Match the processed loudness to the input's, so you compare tone, not level." },
                                        std::tuple { &delta, ids::delta, "Hear only what Unfurl changes." },
                                        std::tuple { &steady, ids::steadyLevel, "Keep the overall level steady over a second or two rather than moment by moment, "
                                                                                "so a kick or a bass note can't lift the top end with it. On in new instances; off is how earlier betas played." },
                                        std::tuple { &longTerm, ids::longTermMatch, "Aim at the balance over several seconds, not just the moment, so the mix as a whole "
                                                                                    "ends up where Amount says, using the whole boost and cut range band by band. Takes a "
                                                                                    "few seconds to settle. On in new instances; off is how earlier betas played." },
                                        std::tuple { &captured, ids::useCaptured, "Aim at the balance you captured (Capture) instead of the Target choice. "
                                                                                  "Turns on by itself when a capture finishes. Off: the Target choice, as before." },
                                        std::tuple { &fullReach, ids::fullReach, "With Long-term on: let the long-term balance use the whole boost and cut range, so "
                                                                                 "Amount 100% gets much closer to the target. Does nothing while Long-term is off. Off: as before." },
                                        std::tuple { &precise, ids::preciseMatch, "With Long-term on: let each band's long-term balance land on its own part of the target "
                                                                            "rather than a blend with its neighbours'. Only the slow, long-term part sharpens; the moment-to-moment "
                                                                            "gains stay as smooth as before. Does nothing while Long-term is off. Off: as before." },
                                        std::tuple { &bandFit, ids::bandFit, "Band fit. With Long-term on: make each band's long-term change land as set, allowing for "
                                                                             "how the EQ curve is drawn between bands, where one band's energy sits close to its "
                                                                             "neighbour's. Does nothing while Long-term is off. Off: as before." },
                                        std::tuple { &clean, ids::clean, "Clean. Normal and High: apply the EQ so a steady tone comes out without the faint "
                                                                         "added tones (about 85 dB down) the standard way leaves, at about twice the processing. "
                                                                         "The EQ curve is a touch smoother. Low latency ignores it. Changing it while playing "
                                                                         "leaves a short gap. On in new instances; off is how earlier betas played." },
                                        std::tuple { &lookAhead, ids::lookAhead, "Look-ahead. Normal and High: on, as in earlier betas, the EQ can start to move up to the "
                                                                                 "latency (about 43 ms in Normal, 85 ms in High, at 48 kHz) before the sound it reacts to. "
                                                                                 "Off, it never moves ahead of what it reacts to (with Phase Minimum and Clean, what comes "
                                                                                 "before a hit is more than 110 dB down) and follows a change that much later. The latency "
                                                                                 "is the same either way. Low latency ignores it." },
                                        std::tuple { &sidechain, ids::sidechain, "Listen to the sidechain input instead: another track's balance sets the EQ this one gets, "
                                                                                 "and Capture learns from it, so a reference can be captured without routing it through. "
                                                                                 "Route a track to Unfurl's sidechain in your DAW; with nothing routed, Unfurl hears its own input. Off: as before." } })
        {
            button->setClickingTogglesState (true);
            button->setTooltip (tip);
            addAndMakeVisible (*button);
        }

        autoGainAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (processor.state(), ids::autoGain, autoGain);
        deltaAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (processor.state(), ids::delta, delta);
        steadyAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (processor.state(), ids::steadyLevel, steady);
        longTermDisplay = std::make_unique<juce::ParameterAttachment> (*processor.state().getParameter (ids::longTermMatch),
                                                                       [this] (float v) { longTerm.setToggleState (v > 0.5f, juce::dontSendNotification); });
        longTermDisplay->sendInitialUpdate();
        longTerm.onClick = [this] { setLongTerm (longTerm.getToggleState()); };
        capturedAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (processor.state(), ids::useCaptured, captured);
        fullReachAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (processor.state(), ids::fullReach, fullReach);
        sidechainAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (processor.state(), ids::sidechain, sidechain);
        preciseAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (processor.state(), ids::preciseMatch, precise);
        bandFitAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (processor.state(), ids::bandFit, bandFit);
        cleanAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (processor.state(), ids::clean, clean);
        lookAheadAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (processor.state(), ids::lookAhead, lookAhead);
        // Full reach, Precise and Band fit ride with Long-term (setLongTerm), so they have no
        // buttons of their own; hosts still list them.
        for (auto* b : { &fullReach, &precise, &bandFit })
            b->setVisible (false);
        quality.setTooltip ("Low latency: no delay, for tracking. Normal: spectral, about 43 ms. High: finer, about 85 ms. "
                            "Changing it while playing leaves a short gap.");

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

        undoButton.onClick = [this] { processor.undoHistory().undo(); };
        redoButton.onClick = [this] { processor.undoHistory().redo(); };

        build.setText (UnfurlProcessor::aboutThisBuild(), juce::dontSendNotification);
        build.setColour (juce::Label::textColourId, colours::dimText);
        build.setFont (juce::FontOptions (11.0f));
        build.setTooltip ("Put this line in bug reports.");
        addAndMakeVisible (build);
        presetChanges = processor.presetManager().changeCount();

        // The size it had in this session, or the default (read first: setting the limits
        // resizes, which records a size).
        const auto saved = processor.editorSize.load();
        setResizable (true, true);
        setResizeLimits (minWidth, minHeight, maxWidth, maxHeight);

        if (saved.x >= minWidth && saved.y >= minHeight && saved.x <= maxWidth && saved.y <= maxHeight)
            setSize (saved.x, saved.y);
        else
            setSize (defaultWidth, defaultHeight);
        setWantsKeyboardFocus (true);

        startTimerHz (30);
    }

    UnfurlEditor::~UnfurlEditor()
    {
        // A drag cut short by the window closing still ends, for the host and the undo history.
        processor.undoHistory().endOpenGestures();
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
        k->label.setText (name, juce::dontSendNotification);
        k->label.setJustificationType (juce::Justification::centred);
        k->label.setColour (juce::Label::textColourId, colours::dimText);
        k->attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (processor.state(), id, k->slider);
        addAndMakeVisible (k->slider);
        addAndMakeVisible (k->label);
        knobOrder.push_back (id);
        knobs[id] = std::move (k);
    }

    void UnfurlEditor::updateLinkEnabled (int mode)
    {
        // Link means something only while the two channels are analysed apart.
        const auto apart = mode == static_cast<int> (StereoMode::leftRight) || mode == static_cast<int> (StereoMode::midSide);
        if (auto* link = knob (ids::stereoLink))
        {
            link->slider.setEnabled (apart);
            link->label.setEnabled (apart);
            link->label.setAlpha (apart ? 1.0f : 0.5f);
        }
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

        selectCurrentPreset();
    }

    void UnfurlEditor::setLongTerm (bool on)
    {
        const UndoHistory::Scope step (processor.undoHistory());
        for (const auto* id : { ids::longTermMatch, ids::fullReach, ids::preciseMatch, ids::bandFit })
        {
            auto* parameter = processor.state().getParameter (id);
            parameter->beginChangeGesture();
            parameter->setValueNotifyingHost (on ? 1.0f : 0.0f);
            parameter->endChangeGesture();
        }
    }

    void UnfurlEditor::selectCurrentPreset()
    {
        const auto& pm = processor.presetManager();
        if (pm.currentFactoryPreset() >= 0)
        {
            presets.setSelectedId (pm.currentFactoryPreset() + 1, juce::dontSendNotification);
            return;
        }

        for (int i = 0; i < userFiles.size(); ++i)
            if (userFiles[i].getFileNameWithoutExtension() == pm.currentName())
            {
                presets.setSelectedId (userPresetIdOffset + i, juce::dontSendNotification);
                return;
            }

        presets.setText (pm.currentName(), juce::dontSendNotification);
    }

    void UnfurlEditor::choosePreset (int itemId)
    {
        if (itemId <= 0)
            return;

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

    void UnfurlEditor::stepPreset (int step)
    {
        const auto count = processor.presetManager().numFactoryPresets();
        const auto current = juce::jmax (0, processor.presetManager().currentFactoryPreset());
        presets.setSelectedId ((current + step + count) % count + 1, juce::sendNotificationSync);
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
                                  if (fc.getResult() == juce::File())
                                      return;

                                  const auto file = fc.getResult().withFileExtension (PresetManager::fileExtension);

                                  if (! processor.presetManager().saveUserPreset (file))
                                  {
                                      juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Preset not saved",
                                                                              "Unfurl couldn't write " + file.getFullPathName() + ".");
                                      return;
                                  }

                                  processor.presetManager().restoreCurrent (-1, file.getFileNameWithoutExtension());
                                  refreshPresetBox();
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

    void UnfurlEditor::updateCaptureButton()
    {
        const auto on = processor.isCapturing();
        const auto reading = processor.isReadingFile();
        capture.setToggleState (on, juce::dontSendNotification);
        capture.setButtonText (on ? "Stop " + juce::String (juce::roundToInt (processor.secondsCaptured())) + " s" : juce::String ("Capture"));
        capture.setEnabled (! reading);
        captureFile.setEnabled (! on && ! reading);
        captureFile.setButtonText (reading ? "..." : "File");

        // A file this window asked for has been read: say so if it made no curve.
        if (awaitingFile && ! reading)
        {
            processor.syncCapturedTarget();
            awaitingFile = false;
            if (const auto error = processor.takeFileCaptureError(); error.isNotEmpty())
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Nothing captured", error);
        }
    }

    void UnfurlEditor::chooseReferenceFile()
    {
        chooser = std::make_unique<juce::FileChooser> ("Capture from a file (several are averaged into one target)", juce::File(), referenceFileWildcards());
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::canSelectMultipleItems,
                              [this] (const juce::FileChooser& fc)
                              {
                                  juce::Array<juce::File> files;
                                  for (const auto& f : fc.getResults())
                                      if (f != juce::File())
                                          files.add (f);
                                  if (! files.isEmpty())
                                      captureFromFiles (files);
                              });
    }

    bool UnfurlEditor::captureFromFile (const juce::File& file)
    {
        return captureFromFiles (juce::Array<juce::File> { file });
    }

    bool UnfurlEditor::captureFromFiles (const juce::Array<juce::File>& files)
    {
        if (! processor.captureFromFiles (files))
            return false;

        awaitingFile = true;
        updateCaptureButton();
        return true;
    }

    bool UnfurlEditor::isInterestedInFileDrag (const juce::StringArray& files)
    {
        return ! referenceFilesIn (files).isEmpty();
    }

    void UnfurlEditor::fileDragEnter (const juce::StringArray&, int, int)
    {
        fileDragOver = true;
        repaint();
    }

    void UnfurlEditor::fileDragExit (const juce::StringArray&)
    {
        fileDragOver = false;
        repaint();
    }

    void UnfurlEditor::filesDropped (const juce::StringArray& files, int, int)
    {
        fileDragOver = false;
        repaint();
        if (const auto references = referenceFilesIn (files); ! references.isEmpty())
            captureFromFiles (references);
    }

    void UnfurlEditor::updateTargetBox()
    {
        // As the engine reads them (ParameterReader): Drums wins over Full mix, which wins
        // over the Target choice.
        auto& state = processor.state();
        auto id = juce::roundToInt (state.getRawParameterValue (ids::targetProfile)->load()) + 1;
        if (state.getRawParameterValue (ids::drumsTarget)->load() > 0.5f)
            id = drumsTargetItem;
        else if (state.getRawParameterValue (ids::mixTarget)->load() > 0.5f)
            id = mixTargetItem;
        if (target.getSelectedId() != id)
            target.setSelectedId (id, juce::dontSendNotification);
    }

    void UnfurlEditor::chooseTarget (int itemId)
    {
        if (itemId <= 0)
            return;

        auto& state = processor.state();
        const auto set = [&state] (const char* id, float plainValue)
        {
            auto* parameter = state.getParameter (id);
            const auto normalised = parameter->convertTo0to1 (plainValue);
            if (std::abs (parameter->getValue() - normalised) < 1.0e-6f)
                return;
            parameter->beginChangeGesture();
            parameter->setValueNotifyingHost (normalised);
            parameter->endChangeGesture();
        };

        // One choice, one undo step, whichever of the three parameters it changes (and none if
        // it changes nothing). Drums and Full mix leave the Target choice as it is. The new
        // curve is set first, and the switches over it are turned off from the weaker up
        // (Full mix, then Drums), so every state the parameters pass through plays the old
        // curve or the new one; undo replays the step in reverse and redo in this order
        // (UndoHistory), so the same holds for them.
        const UndoHistory::Scope step (processor.undoHistory());
        if (itemId == drumsTargetItem)
        {
            set (ids::drumsTarget, 1.0f);
            set (ids::mixTarget, 0.0f);
        }
        else if (itemId == mixTargetItem)
        {
            set (ids::mixTarget, 1.0f);
            set (ids::drumsTarget, 0.0f);
        }
        else
        {
            set (ids::targetProfile, static_cast<float> (itemId - 1));
            set (ids::mixTarget, 0.0f);
            set (ids::drumsTarget, 0.0f);
        }
    }

    void UnfurlEditor::timerCallback()
    {
        if (processor.readDisplay (frame))
            spectrum.setFrame (frame);

        updateCaptureButton();
        updateTargetBox();

        undoButton.setEnabled (processor.undoHistory().canUndo());
        redoButton.setEnabled (processor.undoHistory().canRedo());

        // The host loaded a session or chose a program: catch the preset menu and A/B up.
        if (const auto changes = processor.presetManager().changeCount(); changes != presetChanges)
        {
            presetChanges = changes;
            selectCurrentPreset();
            updateSlotButtons();
        }
    }

    bool UnfurlEditor::keyPressed (const juce::KeyPress& key)
    {
        const auto command = key.getModifiers().isCommandDown();
        if (command && key.getKeyCode() == 'Z')
        {
            key.getModifiers().isShiftDown() ? processor.undoHistory().redo() : processor.undoHistory().undo();
            return true;
        }
        if (command && key.getKeyCode() == 'Y')
        {
            processor.undoHistory().redo();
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

    void UnfurlEditor::paintOverChildren (juce::Graphics& g)
    {
        // A file held over the window: dropping it captures its balance.
        if (fileDragOver)
        {
            g.setColour (colours::accent);
            g.drawRect (getLocalBounds(), 3);
            g.setColour (colours::background.withAlpha (0.85f));
            const auto label = getLocalBounds().withSizeKeepingCentre (300, 40);
            g.fillRoundedRectangle (label.toFloat(), 6.0f);
            g.setColour (colours::text);
            g.setFont (juce::FontOptions (16.0f));
            g.drawText ("Drop to capture its balance", label, juce::Justification::centred);
        }
    }

    void UnfurlEditor::resized()
    {
        processor.editorSize = { getWidth(), getHeight() };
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

        // Controls along the bottom, clear of the resize corner; the build line beneath.
        build.setBounds (area.removeFromBottom (16).withTrimmedRight (40));
        auto controls = area.removeFromBottom (juce::jlimit (140, 210, getHeight() / 4)).reduced (0, 4);
        area.removeFromBottom (4);

        // The target choice on a strip above the display's right-hand end.
        {
            auto strip = area.removeFromTop (28).reduced (0, 2);
            // 654 px of the narrowest window's 736 (inside its margins).
            capture.setBounds (strip.removeFromRight (58));
            strip.removeFromRight (4);
            captureFile.setBounds (strip.removeFromRight (40));
            strip.removeFromRight (4);
            captured.setBounds (strip.removeFromRight (66));
            strip.removeFromRight (4);
            target.setBounds (strip.removeFromRight (92));
            strip.removeFromRight (4);
            targetLabel.setBounds (strip.removeFromRight (44));
            strip.removeFromRight (6);
            phase.setBounds (strip.removeFromRight (82));
            strip.removeFromRight (4);
            phaseLabel.setBounds (strip.removeFromRight (42));
            strip.removeFromRight (4);
            clean.setBounds (strip.removeFromRight (44));
            strip.removeFromRight (6);
            lookAhead.setBounds (strip.removeFromRight (80));
            strip.removeFromRight (6);
            sidechain.setBounds (strip.removeFromRight (64));
        }

        spectrum.setBounds (area.reduced (0, 2));

        // Choices and switches on the right, two columns.
        auto choices = controls.removeFromRight (264);
        const auto rowHeight = choices.getHeight() / 2;
        auto topRow = choices.removeFromTop (rowHeight);
        auto bottomRow = choices;

        const auto placeChoice = [] (juce::Rectangle<int> cell, juce::ComboBox& box, juce::Label& label)
        {
            cell = cell.reduced (4, 4);
            label.setBounds (cell.removeFromTop (16));
            box.setBounds (cell.removeFromTop (26));
        };

        placeChoice (topRow.removeFromLeft (116), quality, qualityLabel);
        {
            // Stereo, with Link to its right.
            auto cell = topRow.reduced (4, 4);
            auto linkCell = cell.removeFromRight (50);
            cell.removeFromRight (4);
            stereoLabel.setBounds (cell.removeFromTop (16));
            stereo.setBounds (cell.removeFromTop (26));
            auto* link = knob (ids::stereoLink);
            link->label.setBounds (linkCell.removeFromTop (16));
            link->slider.setBounds (linkCell.removeFromTop (26));
        }
        placeChoice (bottomRow.removeFromLeft (116), speed, speedLabel);

        // The switches two by two: what you hear with (Auto gain, Delta) above how it works
        // (Steady, Long-term).
        auto switches = bottomRow.reduced (4, 4);
        const auto buttonHeight = juce::jmin (26, (switches.getHeight() - 4) / 2);
        const auto buttonWidth = (switches.getWidth() - 4) / 2;
        auto upper = switches.removeFromTop (buttonHeight);
        switches.removeFromTop (4);
        auto lower = switches.removeFromTop (buttonHeight);
        autoGain.setBounds (upper.removeFromLeft (buttonWidth));
        delta.setBounds (upper.removeFromRight (buttonWidth));
        steady.setBounds (lower.removeFromLeft (buttonWidth));
        longTerm.setBounds (lower.removeFromRight (buttonWidth));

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
