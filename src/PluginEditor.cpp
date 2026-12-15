/* SPDX-License-Identifier: MPL-2.0 */
#include "PluginEditor.h"
#include <algorithm>
#include <cmath>

using namespace an1xui;
using SwitchId = openan1x::AN1xBoard::SwitchId;

OpenAN1xEditor::OpenAN1xEditor(OpenAN1xProcessor& proc)
    : AudioProcessorEditor(&proc),
      processor_(proc),
      keyboard_(proc.keyboardState, juce::MidiKeyboardComponent::horizontalKeyboard) {
    setLookAndFeel(&lookAndFeel_);
    setResizable(false, false);

    // Top Utility Buttons
    loadRomBtn_ = std::make_unique<An1xButton>("LOAD ROM", An1xButton::Style::UtilityPill);
    loadRomBtn_->setTooltip("Load Yamaha AN1x v1.04 1 MB OS ROM (.bin or .zip)");
    loadRomBtn_->onClick = [this] { openRomChooser(); };
    addAndMakeVisible(*loadRomBtn_);

    factoryBtn_ = std::make_unique<An1xButton>("FACTORY", An1xButton::Style::UtilityPill);
    factoryBtn_->setTooltip("Restore all 128 Factory Voices & Patterns into SRAM");
    factoryBtn_->onClick = [this] { processor_.triggerFactoryReset(); syncFromProcessor(); };
    addAndMakeVisible(*factoryBtn_);

    diagBtn_ = std::make_unique<An1xButton>("TEST", An1xButton::Style::UtilityPill);
    diagBtn_->setTooltip("Power-on Yamaha AN1x Factory Diagnostic Test Mode (0 + - + +)");
    diagBtn_->onClick = [this] { processor_.triggerDiagnosticMode(); syncFromProcessor(); };
    addAndMakeVisible(*diagBtn_);

    chordBtn_ = std::make_unique<An1xButton>("CHORD", An1xButton::Style::UtilityPill);
    chordBtn_->setTooltip("Hold to audition a 4-note Am7 chord through real Dual-VOP3 hardware");
    chordBtn_->onStateChange = [this](bool down) { processor_.triggerAuditionChord(down); };
    addAndMakeVisible(*chordBtn_);

    fxToggleBtn_ = std::make_unique<An1xButton>("FX ON", An1xButton::Style::UtilityPill);
    fxToggleBtn_->setTooltip("Toggle Yamaha YSS233 MDSP Stereo Effects (Variation, Delay, Reverb, EQ)");
    fxToggleBtn_->setActive(true);
    fxToggleBtn_->onClick = [this] {
        if (auto* p = processor_.apvts.getParameter("fx_enabled")) {
            bool cur = p->getValue() > 0.5f;
            p->setValueNotifyingHost(cur ? 0.0f : 1.0f);
            syncFromProcessor();
        }
    };
    addAndMakeVisible(*fxToggleBtn_);

    masterSlider_.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    masterSlider_.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    masterSlider_.setTooltip("Master Output Volume");
    addAndMakeVisible(masterSlider_);
    masterAttach_ = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor_.apvts, "master_volume", masterSlider_);

    // Left Performance Controllers
    pitchWheel_.onChange = [this](float v) { processor_.setPitchBendWheel(v); };
    modWheel_.onChange   = [this](float v) { processor_.setModWheel(v); };
    ribbon_.onTouch      = [this](float x, float z, bool t) { processor_.setRibbonController(x, z, t); };
    addAndMakeVisible(pitchWheel_);
    addAndMakeVisible(modWheel_);
    addAndMakeVisible(ribbon_);

    // 8 Front-Panel Control Matrix Knobs (wired to real 10-bit ADC + DAW APVTS automation)
    for (int i = 0; i < 8; ++i) {
        auto& k = knobs_[size_t(i)];
        k.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        k.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
        k.setDoubleClickReturnValue(true, 0.5);
        k.setTooltip("AN1x Hardware Control Knob " + juce::String(i + 1) + " (10-bit ADC)");
        k.onValueChange = [this, i] {
            processor_.setHardwareKnob(i, float(knobs_[size_t(i)].getValue()));
        };
        addAndMakeVisible(k);
        knobAttachments_[size_t(i)] = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
            processor_.apvts, "knob_" + juce::String(i + 1), k);
    }

    // 8 Knob Group Selector Buttons (with real firmware LEDs)
    static constexpr const char* kGroupLabels[8] = {
        "PITCH/LFO", "SYNC/FM", "VCO 1", "VCO 2",
        "MIX/VCF",   "VCF",     "VCA",   "ASSIGN"
    };
    static constexpr SwitchId kGroupSwitches[8] = {
        SwitchId::PtLfo,  SwitchId::SyncFm, SwitchId::Vco1, SwitchId::Vco2,
        SwitchId::MixVcf, SwitchId::Vcf,    SwitchId::Vca,  SwitchId::Assign
    };
    for (int i = 0; i < 8; ++i) {
        groupBtns_[size_t(i)] = std::make_unique<An1xButton>(kGroupLabels[i], An1xButton::Style::GroupKey, true);
        bindHardwareSwitch(groupBtns_[size_t(i)], kGroupSwitches[i]);
        addAndMakeVisible(*groupBtns_[size_t(i)]);
    }

    // Center Backlit LCD (click to browse all 128 Factory/User Voices)
    lcdView_.setTooltip("Click to browse all 128 AN1x Voices");
    lcdView_.onClick = [this] { openPatchBrowser(); };
    addAndMakeVisible(lcdView_);

    // Scene 1/2 & Mode Buttons
    scene1Btn_ = std::make_unique<An1xButton>("SCENE 1", An1xButton::Style::SceneKey, true);
    scene1Btn_->setLedColour(juce::Colour(Palette::kLedRed));
    bindHardwareSwitch(scene1Btn_, SwitchId::Scene1);
    addAndMakeVisible(*scene1Btn_);

    scene2Btn_ = std::make_unique<An1xButton>("SCENE 2", An1xButton::Style::SceneKey, true);
    scene2Btn_->setLedColour(juce::Colour(Palette::kLedGreen));
    bindHardwareSwitch(scene2Btn_, SwitchId::Scene2);
    addAndMakeVisible(*scene2Btn_);

    layerBtn_ = std::make_unique<An1xButton>("LAYER", An1xButton::Style::DarkKey);
    layerBtn_->setSubLabel("DUAL/SPLIT");
    bindHardwareSwitch(layerBtn_, SwitchId::Layer);
    addAndMakeVisible(*layerBtn_);

    portaBtn_ = std::make_unique<An1xButton>("PORTA", An1xButton::Style::DarkKey);
    bindHardwareSwitch(portaBtn_, SwitchId::Portamento);
    addAndMakeVisible(*portaBtn_);

    arpSeqBtn_ = std::make_unique<An1xButton>("ARP/SEQ", An1xButton::Style::DarkKey);
    bindHardwareSwitch(arpSeqBtn_, SwitchId::ArpSeq);
    addAndMakeVisible(*arpSeqBtn_);

    storeBtn_ = std::make_unique<An1xButton>("STORE", An1xButton::Style::DarkKey);
    bindHardwareSwitch(storeBtn_, SwitchId::Store);
    addAndMakeVisible(*storeBtn_);

    browserBtn_ = std::make_unique<An1xButton>("VOICES", An1xButton::Style::AccentKey);
    browserBtn_->setTooltip("Open 128-Voice Factory & User Bank Browser");
    browserBtn_->onClick = [this] { openPatchBrowser(); };
    addAndMakeVisible(*browserBtn_);

    // Right 4x3 Numeric Keypad (exact AN1x switch matrix!)
    struct KeyDef { const char* lbl; const char* sub; SwitchId sw; };
    static constexpr KeyDef kKeypad[12] = {
        { "7", "",    SwitchId::Ten7 },  { "8", "",    SwitchId::Ten8 },  { "9", "",    SwitchId::Ten9 },
        { "4", "",    SwitchId::Ten4 },  { "5", "",    SwitchId::Ten5 },  { "6", "",    SwitchId::Ten6 },
        { "1", "",    SwitchId::Ten1 },  { "2", "",    SwitchId::Ten2 },  { "3", "",    SwitchId::Ten3 },
        { "-", "NO",  SwitchId::PgDec }, { "0", "",    SwitchId::Ten0 },  { "+", "YES", SwitchId::PgInc }
    };
    for (int i = 0; i < 12; ++i) {
        auto style = (i == 9 || i == 11) ? An1xButton::Style::AccentKey : An1xButton::Style::KeypadKey;
        keypadBtns_[size_t(i)] = std::make_unique<An1xButton>(kKeypad[i].lbl, style);
        if (kKeypad[i].sub[0] != '\0') keypadBtns_[size_t(i)]->setSubLabel(kKeypad[i].sub);
        bindHardwareSwitch(keypadBtns_[size_t(i)], kKeypad[i].sw);
        addAndMakeVisible(*keypadBtns_[size_t(i)]);
    }

    prevVoiceBtn_ = std::make_unique<An1xButton>("< VOICE", An1xButton::Style::DarkKey);
    prevVoiceBtn_->setTooltip("Previous Voice (MIDI Program Change)");
    prevVoiceBtn_->onClick = [this] {
        int cur = processor_.getCurrentProgram();
        processor_.setCurrentProgram((cur + 127) % 128);
        syncFromProcessor();
    };
    addAndMakeVisible(*prevVoiceBtn_);

    nextVoiceBtn_ = std::make_unique<An1xButton>("VOICE >", An1xButton::Style::DarkKey);
    nextVoiceBtn_->setTooltip("Next Voice (MIDI Program Change)");
    nextVoiceBtn_->onClick = [this] {
        int cur = processor_.getCurrentProgram();
        processor_.setCurrentProgram((cur + 1) % 128);
        syncFromProcessor();
    };
    addAndMakeVisible(*nextVoiceBtn_);

    panicBtn_ = std::make_unique<An1xButton>("ALL NOTES OFF (PANIC)", An1xButton::Style::DarkKey);
    panicBtn_->onClick = [this] { processor_.sendAllNotesOff(); syncFromProcessor(); };
    addAndMakeVisible(*panicBtn_);

    // Bottom 61-key synthesizer keyboard (C2..C7 = MIDI 36..96)
    keyboard_.setAvailableRange(36, 96);
    keyboard_.setOctaveForMiddleC(4);
    keyboard_.setScrollButtonsVisible(false);
    keyboard_.setKeyWidth(float(kWidth - 40) / 36.0f);
    keyboard_.setColour(juce::MidiKeyboardComponent::whiteNoteColourId, juce::Colour(0xFFF3F5FA));
    keyboard_.setColour(juce::MidiKeyboardComponent::blackNoteColourId, juce::Colour(0xFF151922));
    keyboard_.setColour(juce::MidiKeyboardComponent::keySeparatorLineColourId, juce::Colour(0xFF3A4352));
    keyboard_.setColour(juce::MidiKeyboardComponent::mouseOverKeyOverlayColourId, juce::Colour(0x444FC8FF));
    keyboard_.setColour(juce::MidiKeyboardComponent::keyDownOverlayColourId, juce::Colour(0xBB2565C9));
    addAndMakeVisible(keyboard_);

    setSize(kWidth, kHeight);
    syncFromProcessor();
    startTimerHz(30);
}

OpenAN1xEditor::~OpenAN1xEditor() {
    stopTimer();
    setLookAndFeel(nullptr);
}

void OpenAN1xEditor::bindHardwareSwitch(std::unique_ptr<An1xButton>& btn, SwitchId sw) {
    btn->onStateChange = [this, sw](bool down) {
        processor_.setPanelSwitch(sw, down);
        syncFromProcessor();
    };
}

void OpenAN1xEditor::resized() {
    // Top Header Controls (y = 0..46)
    voiceTelemetryRect_ = { 378.0f, 6.0f, 174.0f, 34.0f };
    stereoMeterRect_    = { 564.0f, 6.0f, 114.0f, 34.0f };

    int ux = 692;
    const int uy = 10, uh = 26, ug = 6;
    loadRomBtn_->setBounds(ux, uy, 76, uh);   ux += 76 + ug;
    factoryBtn_->setBounds(ux, uy, 68, uh);   ux += 68 + ug;
    diagBtn_->setBounds(ux, uy, 54, uh);      ux += 54 + ug;
    chordBtn_->setBounds(ux, uy, 62, uh);     ux += 62 + ug;
    fxToggleBtn_->setBounds(ux, uy, 58, uh);
    masterSlider_.setBounds(1054, 4, 38, 38);

    // Main Cobalt-Blue Control Deck (y = 58..384)
    perfBoxRect_   = { 20.0f,  58.0f, 166.0f, 324.0f };
    matrixBoxRect_ = { 200.0f, 58.0f, 380.0f, 324.0f };
    lcdBoxRect_    = { 594.0f, 58.0f, 342.0f, 324.0f };
    keypadBoxRect_ = { 950.0f, 58.0f, 210.0f, 324.0f };

    // 1. Performance Controllers (Wheels + Ribbon)
    pitchWheel_.setBounds(34, 90, 62, 158);
    modWheel_.setBounds(110, 90, 62, 158);
    ribbon_.setBounds(30, 262, 146, 108);

    // 2. Control Matrix: 8 Knobs + 8 Group Keys
    const int kStartX = 212;
    const int kColW   = 90;
    for (int row = 0; row < 2; ++row) {
        int ky = (row == 0) ? 88 : 186;
        for (int col = 0; col < 4; ++col) {
            int idx = row * 4 + col;
            int cx = kStartX + col * kColW;
            knobs_[size_t(idx)].setBounds(cx + 15, ky, 60, 60);
            knobLabelRects_[size_t(idx)] = { float(cx + 2), float(ky + 62), float(kColW - 4), 16.0f };
        }
    }
    const int gStartX = 212;
    const int gW = 84, gH = 34, gGapX = 7, gGapY = 7;
    for (int i = 0; i < 8; ++i) {
        int r = i / 4;
        int c = i % 4;
        groupBtns_[size_t(i)]->setBounds(gStartX + c * (gW + gGapX), 292 + r * (gH + gGapY), gW, gH);
    }

    // 3. Center LCD + Scenes + FX Status Strip
    lcdView_.setBounds(606, 88, 318, 118);

    scene1Btn_->setBounds(606, 218, 102, 38);
    scene2Btn_->setBounds(714, 218, 102, 38);
    layerBtn_->setBounds(822, 218, 102, 38);

    const int u2y = 264, u2h = 34;
    portaBtn_->setBounds(606, u2y, 75, u2h);
    arpSeqBtn_->setBounds(687, u2y, 75, u2h);
    storeBtn_->setBounds(768, u2y, 75, u2h);
    browserBtn_->setBounds(849, u2y, 75, u2h);

    fxStatusRect_ = { 606.0f, 308.0f, 318.0f, 62.0f };

    // 4. Right 4x3 Numeric Keypad + Voice Prev/Next + Panic
    const int kpX = 964, kpY = 90, kpW = 56, kpH = 42, kpGx = 7, kpGy = 7;
    for (int i = 0; i < 12; ++i) {
        int r = i / 3;
        int c = i % 3;
        keypadBtns_[size_t(i)]->setBounds(kpX + c * (kpW + kpGx), kpY + r * (kpH + kpGy), kpW, kpH);
    }
    prevVoiceBtn_->setBounds(964, 294, 88, 34);
    nextVoiceBtn_->setBounds(1058, 294, 88, 34);
    panicBtn_->setBounds(964, 336, 182, 32);

    // 5. Bottom 61-key Playable Keyboard
    keyboard_.setBounds(20, 402, kWidth - 40, 114);
}

int OpenAN1xEditor::getActiveKnobGroupIndex() const {
    for (int i = 0; i < 8; ++i) {
        if (snap_.ledKnobGroup[size_t(i)]) return i;
    }
    return 5; // Default VCF view when none lit
}

const char* OpenAN1xEditor::getKnobGroupTitle(int g) {
    static constexpr const char* kTitles[8] = {
        "PITCH / LFO", "SYNC / FM", "VCO 1", "VCO 2",
        "MIX / VCF",   "VCF",       "VCA",   "ASSIGN"
    };
    return kTitles[std::clamp(g, 0, 7)];
}

const char* OpenAN1xEditor::getKnobParamLabel(int g, int k) {
    static constexpr const char* kLabels[8][8] = {
        { "LFO1 SPD", "LFO1 DLY", "LFO2 SPD", "PEG DPTH", "PMOD DP", "FMOD DP", "AMOD DP", "PORTA"    }, // PtLfo
        { "SYNC PTC", "SYNC DP",  "FM DEPTH", "FM SRC",   "V1 PMOD", "V1 EDGE", "V2 PMOD", "V2 EDGE"  }, // SyncFm
        { "V1 PITCH", "V1 FINE",  "V1 EDGE",  "V1 PW",    "V1 PWM",  "V1 PMOD", "V1 SYNC", "V1 FM"    }, // Vco1
        { "V2 PITCH", "V2 FINE",  "V2 EDGE",  "V2 PW",    "V2 PWM",  "V2 PMOD", "RING",    "NOISE"    }, // Vco2
        { "VCO1 LVL", "VCO2 LVL", "RING LVL", "NOISE",    "HPF CUT", "CUTOFF",  "RESO",    "FEG DPTH" }, // MixVcf
        { "ATTACK",   "DECAY",    "SUSTAIN",  "RELEASE",  "FEG DPTH","CUTOFF",  "RESO",    "HPF"      }, // Vcf
        { "ATTACK",   "DECAY",    "SUSTAIN",  "RELEASE",  "VOLUME",  "FEEDBACK","VARI FX", "REVERB"   }, // Vca
        { "KNOB 1",   "KNOB 2",   "KNOB 3",   "KNOB 4",   "KNOB 5",  "KNOB 6",  "KNOB 7",  "KNOB 8"   }, // Assign
    };
    return kLabels[std::clamp(g, 0, 7)][std::clamp(k, 0, 7)];
}

const char* OpenAN1xEditor::getVariationFxName(uint8_t t) {
    static constexpr const char* kNames[15] = {
        "THRU", "CHORUS 1", "CHORUS 2", "FLANGER", "SYMPHONIC",
        "PHASER", "AUTO PAN", "ROTARY", "PITCH CHG", "EXCITER",
        "COMPRESSOR", "AUTO WAH", "DISTORTION", "OVERDRIVE", "AMP SIM"
    };
    return kNames[std::min<int>(t, 14)];
}

void OpenAN1xEditor::syncFromProcessor() {
    snap_ = processor_.getUiSnapshot();

    AN1xLcdView::State ls;
    ls.text      = snap_.lcdText;
    ls.cgram     = snap_.cgram;
    ls.displayOn = snap_.displayOn;
    ls.romLoaded = snap_.romLoaded;
    ls.scene1    = snap_.ledScene1;
    ls.scene2    = snap_.ledScene2;
    ls.dualVop3  = snap_.dualVop3;
    ls.fxActive  = processor_.apvts.getRawParameterValue("fx_enabled")->load() > 0.5f;
    ls.voiceNum  = snap_.currentVoice;
    ls.toast     = snap_.statusToast;
    lcdView_.setState(ls);

    scene1Btn_->setLedLit(snap_.ledScene1);
    scene2Btn_->setLedLit(snap_.ledScene2);
    for (int i = 0; i < 8; ++i) {
        groupBtns_[size_t(i)]->setLedLit(snap_.ledKnobGroup[size_t(i)]);
    }

    bool fxOn = ls.fxActive;
    fxToggleBtn_->setLabel(fxOn ? "FX ON" : "FX OFF");
    fxToggleBtn_->setActive(fxOn);

    repaint();
}

void OpenAN1xEditor::timerCallback() {
    syncFromProcessor();
}

void OpenAN1xEditor::openRomChooser() {
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Select Yamaha AN1x v1.04 OS ROM (.bin or .zip)",
        juce::File::getSpecialLocation(juce::File::userHomeDirectory).getChildFile("Downloads"),
        "*.bin;*.zip;*.rom;*.syx");

    fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [this](const juce::FileChooser& fc) {
            auto f = fc.getResult();
            if (!f.existsAsFile()) return;
            if (f.hasFileExtension(".syx")) processor_.loadSysexFromFile(f);
            else                            processor_.loadRomFromFile(f, true);
            syncFromProcessor();
        });
}

void OpenAN1xEditor::openPatchBrowser() {
    auto names = processor_.getAllVoiceNames();
    int current = processor_.getCurrentProgram();

    juce::PopupMenu root;
    root.addSectionHeader("Yamaha AN1x  128 Voices (Live SRAM)");
    for (int bank = 0; bank < 8; ++bank) {
        juce::PopupMenu sub;
        int start = bank * 16;
        for (int i = 0; i < 16; ++i) {
            int idx = start + i;
            sub.addItem(idx + 1, names[size_t(idx)], true, idx == current);
        }
        root.addSubMenu(juce::String::formatted("Voices %03d - %03d", start + 1, start + 16), sub);
    }

    root.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&lcdView_),
        [this](int res) {
            if (res >= 1 && res <= 128) {
                processor_.setCurrentProgram(res - 1);
                syncFromProcessor();
            }
        });
}

bool OpenAN1xEditor::isInterestedInFileDrag(const juce::StringArray& files) {
    for (const auto& f : files) {
        juce::File file(f);
        if (file.hasFileExtension(".bin;.zip;.rom;.syx")) return true;
    }
    return false;
}

void OpenAN1xEditor::filesDropped(const juce::StringArray& files, int, int) {
    dragOver_ = false;
    for (const auto& f : files) {
        juce::File file(f);
        if (file.hasFileExtension(".syx")) processor_.loadSysexFromFile(file);
        else                               processor_.loadRomFromFile(file, true);
    }
    syncFromProcessor();
}

// -----------------------------------------------------------------------------
// Hardware Front-Panel Painting
// -----------------------------------------------------------------------------

void OpenAN1xEditor::drawHeaderBar(juce::Graphics& g) const {
    // Dark anodized brushed header strip
    juce::ColourGradient hdr(juce::Colour(0xFF0E1728), 0.0f, 0.0f,
                             juce::Colour(0xFF090F1B), 0.0f, 46.0f, false);
    g.setGradientFill(hdr);
    g.fillRect(0, 0, kWidth, 46);

    // Metallic divider highlight line between header and cobalt-blue chassis
    g.setColour(juce::Colour(0xFF3E6BB0).withAlpha(0.70f));
    g.fillRect(0, 46, kWidth, 2);

    // Iconic YAMAHA AN1x silver-metallic badge on left
    g.setColour(juce::Colour(Palette::kSilkSub));
    g.setFont(juce::FontOptions(11.0f, juce::Font::bold));
    g.drawText("YAMAHA", 18, 16, 62, 16, juce::Justification::centredLeft);

    g.setColour(juce::Colours::white);
    g.setFont(juce::FontOptions(24.0f, juce::Font::bold | juce::Font::italic));
    g.drawText("AN1x", 82, 8, 84, 28, juce::Justification::centredLeft);

    // Subtle cobalt accent pill badge
    auto tagRect = juce::Rectangle<float>(172.0f, 11.0f, 192.0f, 23.0f);
    g.setColour(juce::Colour(0xFF173669));
    g.fillRoundedRectangle(tagRect, 4.0f);
    g.setColour(juce::Colour(Palette::kAccentCyan).withAlpha(0.55f));
    g.drawRoundedRectangle(tagRect, 4.0f, 0.9f);
    g.setColour(juce::Colour(Palette::kSilkWhite));
    g.setFont(juce::FontOptions(9.5f, juce::Font::bold));
    g.drawFittedText("CONTROL SYNTHESIZER  |  OPENAN1x", tagRect.reduced(6.0f, 0.0f).toNearestInt(),
                     juce::Justification::centred, 1);

    // Master Volume label on far right
    float volPct = processor_.apvts.getRawParameterValue("master_volume")->load() * 100.0f;
    g.setColour(juce::Colour(Palette::kSilkSub));
    g.setFont(juce::FontOptions(9.0f, juce::Font::bold));
    g.drawText("MASTER", 1098, 8, 64, 14, juce::Justification::centredLeft);
    g.setColour(juce::Colour(Palette::kAccentCyan));
    g.setFont(juce::FontOptions(10.5f, juce::Font::bold));
    g.drawText(juce::String(int(std::lround(volPct))) + "%", 1098, 22, 64, 16, juce::Justification::centredLeft);
}

void OpenAN1xEditor::drawVoiceTelemetry(juce::Graphics& g, juce::Rectangle<float> r) const {
    g.setColour(juce::Colour(0xFF070B13));
    g.fillRoundedRectangle(r, 4.0f);
    g.setColour(juce::Colour(0xFF283E63));
    g.drawRoundedRectangle(r, 4.0f, 0.9f);

    for (int chip = 0; chip < 2; ++chip) {
        float ry = r.getY() + 4.0f + float(chip) * 14.0f;
        g.setColour(juce::Colour(Palette::kSilkSub));
        g.setFont(juce::FontOptions(8.5f, juce::Font::bold));
        g.drawText(chip == 0 ? "VOP3-1" : "VOP3-2", int(r.getX() + 6.0f), int(ry), 46, 12,
                   juce::Justification::centredLeft);

        for (int v = 0; v < 5; ++v) {
            float lvl = snap_.voiceLevels[size_t(chip * 5 + v)];
            bool lit = lvl > 0.04f;
            float lx = r.getX() + 56.0f + float(v) * 22.0f;
            auto led = juce::Rectangle<float>(lx, ry + 2.0f, 16.0f, 8.0f);
            juce::Colour c = (chip == 0) ? juce::Colour(Palette::kAccentCyan) : juce::Colour(Palette::kAccentAmber);
            if (lit) {
                float a = std::clamp(0.45f + lvl * 0.55f, 0.45f, 1.0f);
                g.setColour(c.withAlpha(a * 0.35f));
                g.fillRoundedRectangle(led.expanded(2.0f, 1.5f), 3.0f);
                g.setColour(c.withAlpha(a));
                g.fillRoundedRectangle(led, 2.0f);
            } else {
                g.setColour(juce::Colour(0xFF1A2538));
                g.fillRoundedRectangle(led, 2.0f);
            }
            g.setColour(juce::Colours::black.withAlpha(0.45f));
            g.drawRoundedRectangle(led, 2.0f, 0.7f);
        }
    }
}

void OpenAN1xEditor::drawStereoMeters(juce::Graphics& g, juce::Rectangle<float> r) const {
    g.setColour(juce::Colour(0xFF070B13));
    g.fillRoundedRectangle(r, 4.0f);
    g.setColour(juce::Colour(0xFF283E63));
    g.drawRoundedRectangle(r, 4.0f, 0.9f);

    const float peaks[2] = { snap_.peakL, snap_.peakR };
    const char* chLbl[2] = { "L", "R" };
    constexpr int kSegs = 12;

    for (int ch = 0; ch < 2; ++ch) {
        float ry = r.getY() + 5.0f + float(ch) * 13.0f;
        g.setColour(juce::Colour(Palette::kSilkSub));
        g.setFont(juce::FontOptions(8.5f, juce::Font::bold));
        g.drawText(chLbl[ch], int(r.getX() + 5.0f), int(ry - 1.0f), 12, 12, juce::Justification::centredLeft);

        float db = (peaks[ch] > 1e-4f) ? (20.0f * std::log10(peaks[ch])) : -60.0f;
        float norm = std::clamp((db + 42.0f) / 42.0f, 0.0f, 1.0f);
        int litCount = int(std::lround(norm * float(kSegs)));

        for (int s = 0; s < kSegs; ++s) {
            float sx = r.getX() + 20.0f + float(s) * 7.4f;
            auto seg = juce::Rectangle<float>(sx, ry + 1.0f, 5.4f, 8.5f);
            juce::Colour col = (s >= 10) ? juce::Colour(Palette::kLedRed)
                             : (s >= 7)  ? juce::Colour(Palette::kAccentAmber)
                                         : juce::Colour(Palette::kLedGreen);
            g.setColour(s < litCount ? col : col.withAlpha(0.14f));
            g.fillRoundedRectangle(seg, 1.2f);
        }
    }
}

void OpenAN1xEditor::drawModuleFrame(juce::Graphics& g, juce::Rectangle<float> r,
                                     const juce::String& title, const juce::String& rightTag) const {
    // Recessed dark-cobalt sub-panel with crisp Yamaha silkscreen border
    g.setColour(juce::Colour(Palette::kPanelInset).withAlpha(0.68f));
    g.fillRoundedRectangle(r, 6.0f);
    g.setColour(juce::Colour(Palette::kSilkLine));
    g.drawRoundedRectangle(r, 6.0f, 1.0f);

    // Silkscreen title header with subtle horizontal rule
    auto hdr = r.reduced(10.0f, 5.0f).removeFromTop(15.0f);
    g.setColour(juce::Colour(Palette::kSilkWhite));
    g.setFont(juce::FontOptions(10.0f, juce::Font::bold));
    g.drawText(title, hdr.toNearestInt(), juce::Justification::centredLeft);

    if (rightTag.isNotEmpty()) {
        g.setColour(juce::Colour(Palette::kAccentCyan));
        g.setFont(juce::FontOptions(9.5f, juce::Font::bold));
        g.drawText(rightTag, hdr.toNearestInt(), juce::Justification::centredRight);
    }

    g.setColour(juce::Colour(Palette::kSilkLine).withAlpha(0.45f));
    g.drawHorizontalLine(int(hdr.getBottom() + 3.0f), r.getX() + 10.0f, r.getRight() - 10.0f);
}

void OpenAN1xEditor::drawFxStatusStrip(juce::Graphics& g, juce::Rectangle<float> r) const {
    g.setColour(juce::Colour(0xFF0A111F));
    g.fillRoundedRectangle(r, 5.0f);
    g.setColour(juce::Colour(0xFF314D79));
    g.drawRoundedRectangle(r, 5.0f, 1.0f);

    auto inner = r.reduced(10.0f, 6.0f);
    auto top = inner.removeFromTop(16.0f);
    g.setColour(juce::Colour(Palette::kSilkSub));
    g.setFont(juce::FontOptions(9.0f, juce::Font::bold));
    g.drawText("YSS233 MDSP EFFECTS", top.toNearestInt(), juce::Justification::centredLeft);

    bool fxOn = processor_.apvts.getRawParameterValue("fx_enabled")->load() > 0.5f;
    g.setColour(fxOn ? juce::Colour(Palette::kLedGreen) : juce::Colour(Palette::kSilkSub));
    g.drawText(fxOn ? "ACTIVE" : "BYPASSED", top.toNearestInt(), juce::Justification::centredRight);

    auto row1 = inner.removeFromTop(18.0f);
    g.setColour(juce::Colour(Palette::kSilkWhite));
    g.setFont(juce::FontOptions(10.5f, juce::Font::bold));
    juce::String variStr = juce::String("VARI: ") + getVariationFxName(snap_.variType)
                         + " (" + juce::String(int(std::lround(snap_.variWet * 100.0f / 127.0f))) + "%)";
    g.drawFittedText(variStr, row1.removeFromLeft(168.0f).toNearestInt(), juce::Justification::centredLeft, 1);

    juce::String dlyRev = juce::String("DLY ") + juce::String(int(snap_.delayLvl))
                        + "  |  REV " + juce::String(int(snap_.revLvl));
    g.setColour(juce::Colour(Palette::kAccentCyan));
    g.drawFittedText(dlyRev, row1.toNearestInt(), juce::Justification::centredRight, 1);

    auto row2 = inner;
    g.setColour(juce::Colour(Palette::kSilkSub).withAlpha(0.85f));
    g.setFont(juce::FontOptions(9.0f));
    juce::String romInfo = snap_.romLoaded
        ? ("ROM: " + (snap_.romFilename.isNotEmpty() ? snap_.romFilename : juce::String("AN1x 1.04")) + "  |  10-Voice Poly")
        : "No ROM loaded - drag & drop YAMAHA AN1x 1.04.zip or .bin";
    g.drawFittedText(romInfo, row2.toNearestInt(), juce::Justification::centredLeft, 1);
}

void OpenAN1xEditor::paint(juce::Graphics& g) {
    // 1. Metallic Yamaha AN1x Cobalt-Blue Main Chassis
    juce::ColourGradient chassis(juce::Colour(Palette::kCobaltTop), 0.0f, 48.0f,
                                 juce::Colour(Palette::kCobaltBot), 0.0f, 396.0f, false);
    chassis.addColour(0.45, juce::Colour(Palette::kCobaltMid));
    g.setGradientFill(chassis);
    g.fillRect(0, 46, kWidth, 352);

    // Subtle horizontal brushed-aluminum micro-sheen lines across cobalt chassis
    g.setColour(juce::Colours::white.withAlpha(0.024f));
    for (int y = 52; y < 394; y += 3) {
        g.drawHorizontalLine(y, 12.0f, float(kWidth - 12));
    }

    // Dark anodized side cheek rails
    g.setColour(juce::Colour(Palette::kChassisDark));
    g.fillRect(0, 48, 12, kHeight - 48);
    g.fillRect(kWidth - 12, 48, 12, kHeight - 48);
    g.setColour(juce::Colour(0xFF334D77).withAlpha(0.65f));
    g.drawVerticalLine(12, 48.0f, float(kHeight));
    g.drawVerticalLine(kWidth - 13, 48.0f, float(kHeight));

    // Bottom keyboard bed housing + classic crimson felt dust strip
    g.setColour(juce::Colour(0xFF0A0D14));
    g.fillRect(12, 396, kWidth - 24, kHeight - 396);
    g.setColour(juce::Colour(0xFF7B1522));
    g.fillRect(20, 398, kWidth - 40, 4);
    g.setColour(juce::Colour(0xFF2B3E5E));
    g.drawHorizontalLine(396, 12.0f, float(kWidth - 12));

    // 2. Top Header & Live Hardware Meters
    drawHeaderBar(g);
    drawVoiceTelemetry(g, voiceTelemetryRect_);
    drawStereoMeters(g, stereoMeterRect_);

    // 3. Silkscreened Control Modules
    int activeGroup = getActiveKnobGroupIndex();
    drawModuleFrame(g, perfBoxRect_,   "PERFORMANCE");
    drawModuleFrame(g, matrixBoxRect_, "CONTROL MATRIX", juce::String("GROUP: ") + getKnobGroupTitle(activeGroup));
    drawModuleFrame(g, lcdBoxRect_,    "DISPLAY / SCENES",
                    snap_.romLoaded ? juce::String::formatted("VOICE %03d", snap_.currentVoice + 1) : juce::String("OFFLINE"));
    drawModuleFrame(g, keypadBoxRect_, "VOICE / DATA");

    // 4. Dynamic Silkscreen Labels under the 8 Control Knobs
    for (int i = 0; i < 8; ++i) {
        g.setColour(juce::Colour(Palette::kSilkWhite).withAlpha(0.92f));
        g.setFont(juce::FontOptions(9.2f, juce::Font::bold));
        g.drawFittedText(getKnobParamLabel(activeGroup, i),
                         knobLabelRects_[size_t(i)].toNearestInt(),
                         juce::Justification::centred, 1);
    }

    // 5. Live MDSP Effects & Hardware Strip
    drawFxStatusStrip(g, fxStatusRect_);

    // 6. Drag-and-drop overlay highlight
    if (dragOver_) {
        g.setColour(juce::Colour(Palette::kAccentCyan).withAlpha(0.18f));
        g.fillAll();
        g.setColour(juce::Colour(Palette::kAccentCyan));
        g.drawRect(getLocalBounds().reduced(3), 3);
    }
}
