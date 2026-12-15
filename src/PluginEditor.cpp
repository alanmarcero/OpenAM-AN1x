/* SPDX-License-Identifier: MPL-2.0 */
#include "PluginEditor.h"
#include <algorithm>
#include <cmath>

using namespace an1xui;
using SwitchId = openan1x::AN1xBoard::SwitchId;

OpenAN1xEditor::OpenAN1xEditor(OpenAN1xProcessor& proc)
    : AudioProcessorEditor(&proc),
      processor_(proc),
      keyboard_(proc.keyboardState) {
    setLookAndFeel(&lookAndFeel_);
    setResizable(false, false);

    // -------------------------------------------------------------------------
    // Top Anodized Studio Bar Utilities & Master Volume
    // -------------------------------------------------------------------------
    loadRomBtn_ = std::make_unique<An1xButton>("LOAD ROM", An1xButton::Style::UtilitySwitch);
    loadRomBtn_->setTooltip("Load Yamaha AN1x v1.04 1 MB OS ROM (.bin, .zip, or .syx)");
    loadRomBtn_->onClick = [this] { openRomChooser(); };
    addAndMakeVisible(*loadRomBtn_);

    factoryBtn_ = std::make_unique<An1xButton>("FACTORY", An1xButton::Style::UtilitySwitch);
    factoryBtn_->setTooltip("Restore all 128 Factory Voices & Patterns into SRAM");
    factoryBtn_->onClick = [this] { processor_.triggerFactoryReset(); syncFromProcessor(); };
    addAndMakeVisible(*factoryBtn_);

    diagBtn_ = std::make_unique<An1xButton>("TEST", An1xButton::Style::UtilitySwitch);
    diagBtn_->setTooltip("Power-on Yamaha AN1x Factory Diagnostic Test Mode (0 + - + +)");
    diagBtn_->onClick = [this] { processor_.triggerDiagnosticMode(); syncFromProcessor(); };
    addAndMakeVisible(*diagBtn_);

    chordBtn_ = std::make_unique<An1xButton>("CHORD", An1xButton::Style::UtilitySwitch);
    chordBtn_->setTooltip("Hold to audition a rich Am7 chord through real Dual-VOP3 hardware");
    chordBtn_->onStateChange = [this](bool down) { processor_.triggerAuditionChord(down); };
    addAndMakeVisible(*chordBtn_);

    fxToggleBtn_ = std::make_unique<An1xButton>("FX ON", An1xButton::Style::UtilitySwitch);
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

    panicBtn_ = std::make_unique<An1xButton>("PANIC", An1xButton::Style::UtilitySwitch);
    panicBtn_->setTooltip("All Notes Off / Silence all 10 VOP3 voices");
    panicBtn_->onClick = [this] { processor_.sendAllNotesOff(); syncFromProcessor(); };
    addAndMakeVisible(*panicBtn_);

    masterSlider_.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    masterSlider_.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    masterSlider_.setDoubleClickReturnValue(true, 0.85);
    masterSlider_.setTooltip("Master Output Volume");
    masterSlider_.onValueChange = [this] { repaint(); };
    addAndMakeVisible(masterSlider_);
    masterAttach_ = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor_.apvts, "master_volume", masterSlider_);

    // -------------------------------------------------------------------------
    // Left Wing: Sculpted Pitch/Mod Wheels & X/Z Capacitive Ribbon
    // -------------------------------------------------------------------------
    pitchWheel_.onChange = [this](float v) { processor_.setPitchBendWheel(v); };
    modWheel_.onChange   = [this](float v) { processor_.setModWheel(v); };
    ribbon_.onTouch      = [this](float x, float z, bool t) { processor_.setRibbonController(x, z, t); };
    addAndMakeVisible(pitchWheel_);
    addAndMakeVisible(modWheel_);
    addAndMakeVisible(ribbon_);

    // -------------------------------------------------------------------------
    // Center-Left: 8 3D Knurled Control Matrix Knobs + 8 Group Selector Keys
    // -------------------------------------------------------------------------
    for (int i = 0; i < 8; ++i) {
        auto& k = knobs_[size_t(i)];
        k.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        k.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
        k.setDoubleClickReturnValue(true, 0.5);
        k.setTooltip("AN1x Hardware Control Knob " + juce::String(i + 1) + " (10-bit ADC)");
        k.onValueChange = [this, i] {
            processor_.setHardwareKnob(i, float(knobs_[size_t(i)].getValue()));
            repaint();
        };
        addAndMakeVisible(k);
        knobAttachments_[size_t(i)] = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
            processor_.apvts, "knob_" + juce::String(i + 1), k);
    }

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

    // -------------------------------------------------------------------------
    // Center-Right: Unified Smoked-Acrylic LCD Visor + Scene & Mode Deck
    // -------------------------------------------------------------------------
    lcdView_.setTooltip("Click to browse all 128 AN1x Factory & User Voices");
    lcdView_.onClick = [this] { openPatchBrowser(); };
    addAndMakeVisible(lcdView_);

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

    // -------------------------------------------------------------------------
    // Right Wing: 4x3 Numeric Keypad + Quick Voice Step Keys
    // -------------------------------------------------------------------------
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

    // -------------------------------------------------------------------------
    // Bottom 3D 61-Key Synthesizer Keyboard
    // -------------------------------------------------------------------------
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
    // -------------------------------------------------------------------------
    // Top Anodized Studio Bar (y = 0..38)
    // -------------------------------------------------------------------------
    int ux = 716;
    const int uy = 6, uh = 26, ug = 6;
    loadRomBtn_->setBounds(ux, uy, 72, uh);   ux += 72 + ug;
    factoryBtn_->setBounds(ux, uy, 64, uh);   ux += 64 + ug;
    diagBtn_->setBounds(ux, uy, 48, uh);      ux += 48 + ug;
    chordBtn_->setBounds(ux, uy, 56, uh);     ux += 56 + ug;
    fxToggleBtn_->setBounds(ux, uy, 54, uh);  ux += 54 + ug;
    panicBtn_->setBounds(ux, uy, 52, uh);

    masterSlider_.setBounds(1110, 3, 32, 32);

    // -------------------------------------------------------------------------
    // Zone 1: Left Wing — Brand Emblem + Wheels + Ribbon (x = 34..214)
    // -------------------------------------------------------------------------
    pitchWheel_.setBounds(38, 124, 80, 180);
    modWheel_.setBounds(130, 124, 80, 180);
    ribbon_.setBounds(38, 316, 172, 118);

    // -------------------------------------------------------------------------
    // Zone 2: Center-Left — Control Matrix (x = 236..628, w = 392)
    // -------------------------------------------------------------------------
    signalFlowRect_ = { 236.0f, 66.0f, 392.0f, 20.0f };

    const int kStartX = 236;
    const int kColW   = 98;
    for (int row = 0; row < 2; ++row) {
        const int ky = (row == 0) ? 94 : 208;
        for (int col = 0; col < 4; ++col) {
            const int idx = row * 4 + col;
            const int cx  = kStartX + col * kColW;
            knobs_[size_t(idx)].setBounds(cx + 15, ky, 68, 68);
            knobLabelRects_[size_t(idx)] = { float(cx + 2), float(ky + 69), float(kColW - 4), 14.0f };
            knobValueRects_[size_t(idx)] = { float(cx + 26), float(ky + 84), 46.0f, 15.0f };
        }
    }

    const int gW = 92, gH = 44, gGapX = 8, gGapY = 8;
    for (int i = 0; i < 8; ++i) {
        const int r = i / 4;
        const int c = i % 4;
        groupBtns_[size_t(i)]->setBounds(kStartX + c * (gW + gGapX), 338 + r * (gH + gGapY), gW, gH);
    }

    // -------------------------------------------------------------------------
    // Zone 3: Center-Right — Smoked-Acrylic Visor + Scenes + MDSP (x = 652..992, w = 340)
    // -------------------------------------------------------------------------
    lcdView_.setBounds(652, 48, 340, 206);

    scene1Btn_->setBounds(652, 266, 108, 42);
    scene2Btn_->setBounds(768, 266, 108, 42);
    layerBtn_->setBounds(884, 266, 108, 42);

    portaBtn_->setBounds(652, 316, 79, 38);
    arpSeqBtn_->setBounds(738, 316, 79, 38);
    storeBtn_->setBounds(824, 316, 79, 38);
    browserBtn_->setBounds(910, 316, 82, 38);

    fxStripRect_ = { 652.0f, 366.0f, 340.0f, 68.0f };

    // -------------------------------------------------------------------------
    // Zone 4: Right Wing — Voice / Data Entry Keypad + Spec Plate (x = 1016..1204, w = 188)
    // -------------------------------------------------------------------------
    voiceBadgeRect_ = { 1126.0f, 48.0f, 78.0f, 38.0f };

    const int kpX = 1016, kpY = 96, kpW = 58, kpH = 44, kpGx = 7, kpGy = 8;
    for (int i = 0; i < 12; ++i) {
        const int r = i / 3;
        const int c = i % 3;
        keypadBtns_[size_t(i)]->setBounds(kpX + c * (kpW + kpGx), kpY + r * (kpH + kpGy), kpW, kpH);
    }

    prevVoiceBtn_->setBounds(1016, 316, 90, 38);
    nextVoiceBtn_->setBounds(1114, 316, 90, 38);

    specPlateRect_ = { 1016.0f, 366.0f, 188.0f, 68.0f };

    // -------------------------------------------------------------------------
    // Bottom 3D 61-Key Synthesizer Keyboard (x = 24..1216, y = 459..592)
    // -------------------------------------------------------------------------
    keyboard_.setBounds(24, 459, kWidth - 48, 133);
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
        { "LFO1 SPD", "LFO1 DLY", "LFO2 SPD", "PEG DPTH", "PMOD DP", "FMOD DP", "AMOD DP", "PORTA"    },
        { "SYNC PTC", "SYNC DP",  "FM DEPTH", "FM SRC",   "V1 PMOD", "V1 EDGE", "V2 PMOD", "V2 EDGE"  },
        { "V1 PITCH", "V1 FINE",  "V1 EDGE",  "V1 PW",    "V1 PWM",  "V1 PMOD", "V1 SYNC", "V1 FM"    },
        { "V2 PITCH", "V2 FINE",  "V2 EDGE",  "V2 PW",    "V2 PWM",  "V2 PMOD", "RING",    "NOISE"    },
        { "VCO1 LVL", "VCO2 LVL", "RING LVL", "NOISE",    "HPF CUT", "CUTOFF",  "RESO",    "FEG DPTH" },
        { "ATTACK",   "DECAY",    "SUSTAIN",  "RELEASE",  "FEG DPTH","CUTOFF",  "RESO",    "HPF"      },
        { "ATTACK",   "DECAY",    "SUSTAIN",  "RELEASE",  "VOLUME",  "FEEDBACK","VARI FX", "REVERB"   },
        { "KNOB 1",   "KNOB 2",   "KNOB 3",   "KNOB 4",   "KNOB 5",  "KNOB 6",  "KNOB 7",  "KNOB 8"   },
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
    ls.text        = snap_.lcdText;
    ls.cgram       = snap_.cgram;
    ls.displayOn   = snap_.displayOn;
    ls.romLoaded   = snap_.romLoaded;
    ls.scene1      = snap_.ledScene1;
    ls.scene2      = snap_.ledScene2;
    ls.dualVop3    = snap_.dualVop3;
    ls.fxActive    = processor_.apvts.getRawParameterValue("fx_enabled")->load() > 0.5f;
    ls.voiceNum    = snap_.currentVoice;
    ls.toast       = snap_.statusToast;
    ls.peakL       = snap_.peakL;
    ls.peakR       = snap_.peakR;
    ls.voiceLevels = snap_.voiceLevels;
    ls.scope       = snap_.scope;
    lcdView_.setState(ls);

    scene1Btn_->setLedLit(snap_.ledScene1);
    scene2Btn_->setLedLit(snap_.ledScene2);
    for (int i = 0; i < 8; ++i) {
        groupBtns_[size_t(i)]->setLedLit(snap_.ledKnobGroup[size_t(i)]);
    }

    fxToggleBtn_->setLabel(ls.fxActive ? "FX ON" : "FX OFF");
    fxToggleBtn_->setActive(ls.fxActive);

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
    root.addSectionHeader("Yamaha AN1x - 128 Voices (Live SRAM)");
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
// Industrial Hardware Surface Painting
// -----------------------------------------------------------------------------

void OpenAN1xEditor::drawTopStudioBar(juce::Graphics& g) const {
    juce::ColourGradient hdr(juce::Colour(Palette::kHeaderTop), 0.0f, 0.0f,
                             juce::Colour(Palette::kHeaderBot), 0.0f, 38.0f, false);
    g.setGradientFill(hdr);
    g.fillRect(0, 0, kWidth, 38);

    // Subtle top anodized rim highlight
    g.setColour(juce::Colours::white.withAlpha(0.08f));
    g.drawHorizontalLine(0, 0.0f, float(kWidth));

    // Left: Crisp YAMAHA silver wordmark + OpenAM-AN1x studio badge + live engine specs
    g.setColour(juce::Colour(Palette::kChromeLight));
    g.setFont(juce::FontOptions(13.0f, juce::Font::bold));
    g.drawText("YAMAHA", 24, 10, 74, 18, juce::Justification::centredLeft);

    auto pill = juce::Rectangle<float>(104.0f, 9.0f, 90.0f, 20.0f);
    g.setColour(juce::Colour(0xFF142E5C));
    g.fillRoundedRectangle(pill, 3.5f);
    g.setColour(juce::Colour(Palette::kAccentCyan).withAlpha(0.55f));
    g.drawRoundedRectangle(pill, 3.5f, 0.9f);
    g.setColour(juce::Colour(Palette::kAccentCyan));
    g.setFont(juce::FontOptions(9.8f, juce::Font::bold));
    g.drawFittedText("OpenAM-AN1x", pill.reduced(4.0f, 0.0f).toNearestInt(), juce::Justification::centred, 1);

    // Hardware architecture status readout
    auto dotRect = juce::Rectangle<float>(202.0f, 16.0f, 6.0f, 6.0f);
    drawLedJewel(g, dotRect,
                 snap_.romLoaded ? juce::Colour(Palette::kLedGreen) : juce::Colour(Palette::kAccentAmber),
                 true, 0.92f);

    g.setColour(snap_.romLoaded ? juce::Colour(Palette::kSilkMuted) : juce::Colour(Palette::kAccentAmber));
    g.setFont(juce::FontOptions(9.6f, juce::Font::bold));
    juce::String hwSpec = snap_.romLoaded
        ? "AN1x OS v1.04   |   H8/3002 16MHz   |   2x YSS236 VOP3   |   YSS233 MDSP"
        : "NO OS ROM LOADED   |   CLICK LOAD ROM OR DRAG & DROP AN1x 1.04 .BIN / .ZIP";
    g.drawFittedText(hwSpec, 216, 10, 488, 18, juce::Justification::centredLeft, 1);

    // Subtle etched vertical separator before Master section
    g.setColour(juce::Colours::white.withAlpha(0.12f));
    g.drawVerticalLine(1098, 7.0f, 31.0f);

    // Master Volume label & numeric percentage
    const float volPct = processor_.apvts.getRawParameterValue("master_volume")->load() * 100.0f;
    g.setColour(juce::Colour(Palette::kSilkMuted));
    g.setFont(juce::FontOptions(8.4f, juce::Font::bold));
    g.drawText("MASTER", 1148, 6, 68, 12, juce::Justification::centredLeft);

    g.setColour(juce::Colour(Palette::kAccentCyan));
    g.setFont(juce::FontOptions(11.0f, juce::Font::bold));
    g.drawText(juce::String(int(std::lround(volPct))) + "%", 1148, 18, 68, 16, juce::Justification::centredLeft);
}

void OpenAN1xEditor::drawSideCheeks(juce::Graphics& g) const {
    // Left Sculpted Dark-Graphite Cheek Block (x = 0..24, y = 38..600)
    {
        auto r = juce::Rectangle<float>(0.0f, 38.0f, 24.0f, float(kHeight - 38));
        juce::ColourGradient cg(juce::Colour(Palette::kCheekBot), r.getX(), 0.0f,
                                juce::Colour(Palette::kCheekMid), r.getRight(), 0.0f, false);
        cg.addColour(0.32, juce::Colour(Palette::kCheekTop));
        cg.addColour(0.75, juce::Colour(0xFF1A202B));
        cg.addColour(0.95, juce::Colour(0xFF0A0D13));
        g.setGradientFill(cg);
        g.fillRect(r);

        // Specular ridge + recessed metallic seam against cobalt faceplate
        g.setColour(juce::Colours::white.withAlpha(0.10f));
        g.drawVerticalLine(7, 38.0f, float(kHeight));
        g.setColour(juce::Colours::black.withAlpha(0.80f));
        g.drawVerticalLine(23, 38.0f, float(kHeight));
        g.setColour(juce::Colours::white.withAlpha(0.14f));
        g.drawVerticalLine(24, 38.0f, 452.0f);

        drawChassisScrew(g, 12.0f, 64.0f, 4.3f);
        drawChassisScrew(g, 12.0f, 430.0f, 4.3f);
    }

    // Right Sculpted Dark-Graphite Cheek Block (x = 1216..1240, y = 38..600)
    {
        auto r = juce::Rectangle<float>(float(kWidth - 24), 38.0f, 24.0f, float(kHeight - 38));
        juce::ColourGradient cg(juce::Colour(0xFF0A0D13), r.getX(), 0.0f,
                                juce::Colour(Palette::kCheekBot), r.getRight(), 0.0f, false);
        cg.addColour(0.05, juce::Colour(0xFF1A202B));
        cg.addColour(0.68, juce::Colour(Palette::kCheekTop));
        g.setGradientFill(cg);
        g.fillRect(r);

        g.setColour(juce::Colours::white.withAlpha(0.10f));
        g.drawVerticalLine(kWidth - 8, 38.0f, float(kHeight));
        g.setColour(juce::Colours::black.withAlpha(0.80f));
        g.drawVerticalLine(kWidth - 24, 38.0f, float(kHeight));
        g.setColour(juce::Colours::white.withAlpha(0.12f));
        g.drawVerticalLine(kWidth - 25, 38.0f, 452.0f);

        drawChassisScrew(g, float(kWidth - 12), 64.0f, 4.3f);
        drawChassisScrew(g, float(kWidth - 12), 430.0f, 4.3f);
    }
}

void OpenAN1xEditor::drawCobaltFaceplate(juce::Graphics& g) const {
    auto face = juce::Rectangle<float>(24.0f, 38.0f, float(kWidth - 48), 414.0f);

    // 1. Signature 1997 Yamaha AN1x Metallic Electric-Cobalt Radial Studio Spotlight
    juce::ColourGradient spot(juce::Colour(Palette::kCobaltHi), 590.0f, 118.0f,
                              juce::Colour(Palette::kCobaltDeep), 40.0f, 440.0f, true);
    spot.addColour(0.45, juce::Colour(Palette::kCobaltMid));
    g.setGradientFill(spot);
    g.fillRect(face);

    // Subtle vertical anodized darkening toward the bottom keybed edge
    juce::ColourGradient vShade(juce::Colours::white.withAlpha(0.045f), 0.0f, face.getY(),
                                juce::Colours::black.withAlpha(0.22f), 0.0f, face.getBottom(), false);
    g.setGradientFill(vShade);
    g.fillRect(face);

    // 2. Fine horizontal brushed-aluminum micro-grain lines across the cobalt metal
    for (int y = int(face.getY()) + 4; y < int(face.getBottom()) - 4; y += 2) {
        g.setColour(((y & 2) == 0) ? juce::Colours::white.withAlpha(0.022f)
                                   : juce::Colours::black.withAlpha(0.022f));
        g.drawHorizontalLine(y, face.getX(), face.getRight());
    }

    // 3. Machined brushed-silver top & bottom chamfered trim rails
    juce::ColourGradient topRail(juce::Colour(0xFF8CA9D4), 0.0f, 38.0f,
                                 juce::Colour(0xFF1A3A6E), 0.0f, 42.0f, false);
    g.setGradientFill(topRail);
    g.fillRect(24, 38, kWidth - 48, 3);
    g.setColour(juce::Colours::black.withAlpha(0.45f));
    g.drawHorizontalLine(41, 24.0f, float(kWidth - 24));

    juce::ColourGradient botRail(juce::Colour(0xFF5D81BA), 0.0f, 448.0f,
                                 juce::Colour(0xFF0A1426), 0.0f, 452.0f, false);
    g.setGradientFill(botRail);
    g.fillRect(24, 448, kWidth - 48, 4);

    // 4. Clean etched Yamaha silkscreen vertical zone dividers (no boxy dark cards!)
    const int dividers[3] = { 225, 640, 1004 };
    for (int dx : dividers) {
        g.setColour(juce::Colours::black.withAlpha(0.32f));
        g.drawVerticalLine(dx, 50.0f, 436.0f);
        g.setColour(juce::Colour(Palette::kSilkRule).withAlpha(0.38f));
        g.drawVerticalLine(dx + 1, 50.0f, 436.0f);
    }

    // 5. Recessed dark keybed housing + authentic crimson velvet felt dust strip + lower front lip
    g.setColour(juce::Colour(0xFF080B11));
    g.fillRect(24, 452, kWidth - 48, kHeight - 452);

    juce::ColourGradient felt(juce::Colour(0xFF941525), 0.0f, 453.0f,
                              juce::Colour(0xFF3E070E), 0.0f, 460.0f, false);
    g.setGradientFill(felt);
    g.fillRect(24, 453, kWidth - 48, 7);
    g.setColour(juce::Colours::white.withAlpha(0.10f));
    g.drawHorizontalLine(453, 24.0f, float(kWidth - 24));

    // Machined front chassis lip below keybed (y = 592..600)
    juce::ColourGradient frontLip(juce::Colour(0xFF1A2230), 0.0f, 592.0f,
                                  juce::Colour(0xFF090C12), 0.0f, 600.0f, false);
    g.setGradientFill(frontLip);
    g.fillRect(24, 592, kWidth - 48, 8);
    g.setColour(juce::Colours::white.withAlpha(0.12f));
    g.drawHorizontalLine(593, 24.0f, float(kWidth - 24));
}

void OpenAN1xEditor::drawLeftBrandEmblem(juce::Graphics& g) const {
    // Iconic bold slanted chrome-metallic "AN1x" front-panel badge
    auto logoRect = juce::Rectangle<float>(38.0f, 44.0f, 172.0f, 44.0f);
    juce::Font logoFont(juce::FontOptions(38.0f, juce::Font::bold | juce::Font::italic));
    g.setFont(logoFont);

    // Etched drop-shadow onto cobalt aluminum
    g.setColour(juce::Colours::black.withAlpha(0.55f));
    g.drawText("AN1x", logoRect.translated(1.5f, 2.2f).toNearestInt(), juce::Justification::centredLeft);

    // Brushed chrome vertical metallic gradient on letters
    juce::ColourGradient chrome(juce::Colours::white, logoRect.getX(), logoRect.getY() + 4.0f,
                                juce::Colour(0xFF9EB5D8), logoRect.getX(), logoRect.getBottom() - 2.0f, false);
    chrome.addColour(0.48, juce::Colour(Palette::kChromeLight));
    chrome.addColour(0.54, juce::Colour(0xFF7D97BE));
    chrome.addColour(0.78, juce::Colour(0xFFD5E4F7));
    g.setGradientFill(chrome);
    g.drawText("AN1x", logoRect.toNearestInt(), juce::Justification::centredLeft);

    // Sleek glowing metallic accent underline
    juce::ColourGradient lineGrad(juce::Colour(Palette::kAccentCyan), 38.0f, 90.0f,
                                  juce::Colours::transparentWhite, 210.0f, 90.0f, false);
    lineGrad.addColour(0.45, juce::Colours::white.withAlpha(0.80f));
    g.setGradientFill(lineGrad);
    g.fillRect(38.0f, 90.0f, 172.0f, 1.6f);

    // Crisp silkscreen model designation
    g.setColour(juce::Colour(Palette::kSilkBright));
    g.setFont(juce::FontOptions(9.2f, juce::Font::bold));
    g.drawText("CONTROL SYNTHESIZER", 38, 95, 172, 12, juce::Justification::centredLeft);

    g.setColour(juce::Colour(Palette::kAccentCyan).withAlpha(0.88f));
    g.setFont(juce::FontOptions(8.2f, juce::Font::bold));
    g.drawText("VIRTUAL ANALOG", 38, 107, 172, 11, juce::Justification::centredLeft);
}

void OpenAN1xEditor::drawSignalFlowDiagram(juce::Graphics& g, juce::Rectangle<float> r, int activeGroup) const {
    // 6-stage interactive analog signal path silkscreen
    static constexpr const char* kStages[6] = { "LFO/FM", "VCO 1/2", "MIX", "VCF", "VCA", "MDSP" };

    // Map active firmware Knob Group (0..7) -> highlighted stage(s)
    bool stageLit[6] = { false, false, false, false, false, false };
    switch (activeGroup) {
        case 0: stageLit[0] = true; break;                        // PITCH/LFO
        case 1: stageLit[0] = true; stageLit[1] = true; break;    // SYNC/FM
        case 2: case 3: stageLit[1] = true; break;                // VCO 1 / VCO 2
        case 4: stageLit[2] = true; stageLit[3] = true; break;    // MIX/VCF
        case 5: stageLit[3] = true; break;                        // VCF
        case 6: stageLit[4] = true; stageLit[5] = true; break;    // VCA / FX
        default: stageLit[5] = true; break;                       // ASSIGN
    }

    const float gap = 11.0f;
    const float boxW = (r.getWidth() - gap * 5.0f) / 6.0f;
    const float cy = r.getCentreY();

    for (int i = 0; i < 6; ++i) {
        auto box = juce::Rectangle<float>(r.getX() + float(i) * (boxW + gap), r.getY() + 1.0f, boxW, r.getHeight() - 2.0f);
        const bool lit = stageLit[i];

        if (lit) {
            g.setColour(juce::Colour(Palette::kAccentCyan).withAlpha(0.22f));
            g.fillRoundedRectangle(box.expanded(1.0f), 3.5f);
            g.setColour(juce::Colour(0xFF0E2C59));
            g.fillRoundedRectangle(box, 3.0f);
            g.setColour(juce::Colour(Palette::kAccentCyan));
            g.drawRoundedRectangle(box, 3.0f, 1.1f);
            g.setColour(juce::Colours::white);
        } else {
            g.setColour(juce::Colour(0xFF0B1C3A).withAlpha(0.68f));
            g.fillRoundedRectangle(box, 3.0f);
            g.setColour(juce::Colour(Palette::kSilkRule).withAlpha(0.45f));
            g.drawRoundedRectangle(box, 3.0f, 0.8f);
            g.setColour(juce::Colour(Palette::kSilkMuted).withAlpha(0.85f));
        }

        g.setFont(juce::FontOptions(8.4f, juce::Font::bold));
        g.drawFittedText(kStages[i], box.toNearestInt(), juce::Justification::centred, 1);

        // Silkscreen signal routing arrow between stages
        if (i < 5) {
            float ax0 = box.getRight() + 1.5f;
            float ax1 = box.getRight() + gap - 2.0f;
            g.setColour(juce::Colour(lit ? Palette::kAccentCyan : Palette::kSilkMuted).withAlpha(lit ? 0.85f : 0.45f));
            g.drawLine(ax0, cy, ax1, cy, 1.1f);
            g.drawLine(ax1 - 2.6f, cy - 2.3f, ax1, cy, 1.1f);
            g.drawLine(ax1 - 2.6f, cy + 2.3f, ax1, cy, 1.1f);
        }
    }
}

void OpenAN1xEditor::drawFxStatusStrip(juce::Graphics& g, juce::Rectangle<float> r) const {
    // Recessed smoked-glass YSS233 MDSP Effects module
    g.setColour(juce::Colours::white.withAlpha(0.10f));
    g.fillRoundedRectangle(r, 6.0f);
    auto body = r.reduced(1.0f);
    juce::ColourGradient bg(juce::Colour(0xFF101826), body.getX(), body.getY(),
                            juce::Colour(0xFF060A11), body.getX(), body.getBottom(), false);
    g.setGradientFill(bg);
    g.fillRoundedRectangle(body, 5.5f);
    g.setColour(juce::Colour(0xFF2B4369));
    g.drawRoundedRectangle(body, 5.5f, 1.0f);

    auto inner = body.reduced(10.0f, 6.0f);
    auto top = inner.removeFromTop(14.0f);

    g.setColour(juce::Colour(Palette::kSilkMuted));
    g.setFont(juce::FontOptions(8.6f, juce::Font::bold));
    g.drawText("YSS233 MDSP EFFECTS", top.toNearestInt(), juce::Justification::centredLeft);

    const bool fxOn = processor_.apvts.getRawParameterValue("fx_enabled")->load() > 0.5f;
    drawLedJewel(g, { top.getRight() - 48.0f, top.getCentreY() - 2.5f, 5.5f, 5.5f },
                 juce::Colour(Palette::kLedGreen), fxOn, 0.95f);
    g.setColour(fxOn ? juce::Colour(Palette::kLedGreen) : juce::Colour(Palette::kSilkMuted));
    g.drawText(fxOn ? "ACTIVE" : "BYPASS", top.toNearestInt(), juce::Justification::centredRight);

    // 3 structured effect slots: VARIATION | DELAY | REVERB
    inner.removeFromTop(3.0f);
    auto mid = inner.removeFromTop(21.0f);
    const float wVari = 152.0f, wDly = 78.0f;

    auto drawCell = [&](juce::Rectangle<float> c, const juce::String& k, const juce::String& v, juce::Colour vc) {
        g.setColour(juce::Colour(0xFF0A111D));
        g.fillRoundedRectangle(c, 3.0f);
        g.setColour(juce::Colour(0xFF223759));
        g.drawRoundedRectangle(c, 3.0f, 0.75f);
        auto t = c.reduced(6.0f, 0.0f);
        g.setColour(juce::Colour(Palette::kSilkMuted).withAlpha(0.75f));
        g.setFont(juce::FontOptions(8.0f, juce::Font::bold));
        g.drawText(k, t.toNearestInt(), juce::Justification::centredLeft);
        g.setColour(vc);
        g.setFont(juce::FontOptions(9.6f, juce::Font::bold));
        g.drawFittedText(v, t.toNearestInt(), juce::Justification::centredRight, 1);
    };

    juce::String variVal = juce::String(getVariationFxName(snap_.variType))
                         + " " + juce::String(int(std::lround(snap_.variWet * 100.0f / 127.0f))) + "%";
    drawCell(mid.removeFromLeft(wVari), "VARI", variVal, juce::Colours::white);
    mid.removeFromLeft(6.0f);
    drawCell(mid.removeFromLeft(wDly), "DLY", juce::String(int(snap_.delayLvl)), juce::Colour(Palette::kAccentCyan));
    mid.removeFromLeft(6.0f);
    drawCell(mid, "REV", juce::String(int(snap_.revLvl)), juce::Colour(Palette::kAccentCyan));

    // Bottom ROM / polyphony strip
    inner.removeFromTop(3.0f);
    g.setColour(juce::Colour(Palette::kSilkMuted).withAlpha(0.75f));
    g.setFont(juce::FontOptions(8.4f));
    juce::String romInfo = snap_.romLoaded
        ? ("ROM: " + (snap_.romFilename.isNotEmpty() ? snap_.romFilename : juce::String("AN1x 1.04"))
           + "  |  10-Voice Dual-VOP3  |  44.1 kHz")
        : "No ROM loaded - drag & drop YAMAHA AN1x 1.04.zip or .bin";
    g.drawFittedText(romInfo, inner.toNearestInt(), juce::Justification::centredLeft, 1);
}

void OpenAN1xEditor::drawVoiceNumberBadge(juce::Graphics& g, juce::Rectangle<float> r) const {
    // Recessed smoked-glass luminous 3-digit voice counter badge
    g.setColour(juce::Colours::white.withAlpha(0.10f));
    g.fillRoundedRectangle(r, 5.5f);
    auto glass = r.reduced(1.0f);
    juce::ColourGradient bg(juce::Colour(0xFF0A101B), glass.getX(), glass.getY(),
                            juce::Colour(0xFF04070D), glass.getX(), glass.getBottom(), false);
    g.setGradientFill(bg);
    g.fillRoundedRectangle(glass, 4.8f);
    g.setColour(juce::Colour(0xFF2D4975));
    g.drawRoundedRectangle(glass, 4.8f, 1.0f);

    juce::String digits = snap_.romLoaded
        ? juce::String::formatted("%03d", snap_.currentVoice + 1)
        : "---";

    // Soft phosphor glow + crisp luminous readout
    g.setFont(juce::FontOptions(22.0f, juce::Font::bold));
    g.setColour(juce::Colour(Palette::kLcdGlowCtr).withAlpha(0.24f));
    g.drawText(digits, glass.translated(0.0f, 0.5f).toNearestInt(), juce::Justification::centred);
    g.setColour(snap_.romLoaded ? juce::Colour(Palette::kLcdGlowCtr) : juce::Colour(Palette::kSilkMuted));
    g.drawText(digits, glass.toNearestInt(), juce::Justification::centred);
}

void OpenAN1xEditor::drawHardwareSpecPlate(juce::Graphics& g, juce::Rectangle<float> r) const {
    // Authentic recessed anodized metal Yamaha serial/architecture nameplate with rivets
    g.setColour(juce::Colours::white.withAlpha(0.08f));
    g.fillRoundedRectangle(r, 5.5f);
    auto plate = r.reduced(1.0f);
    juce::ColourGradient grad(juce::Colour(0xFF141E2F), plate.getX(), plate.getY(),
                              juce::Colour(0xFF090F1A), plate.getX(), plate.getBottom(), false);
    g.setGradientFill(grad);
    g.fillRoundedRectangle(plate, 5.0f);
    g.setColour(juce::Colour(0xFF314D78));
    g.drawRoundedRectangle(plate, 5.0f, 1.0f);

    // 2 tiny machined aluminum rivets on left/right center
    auto drawRivet = [&](float rx, float ry) {
        g.setColour(juce::Colours::black.withAlpha(0.6f));
        g.fillEllipse(rx - 2.6f, ry - 2.6f, 5.2f, 5.2f);
        g.setColour(juce::Colour(0xFF6B81A3));
        g.fillEllipse(rx - 2.0f, ry - 2.0f, 4.0f, 4.0f);
        g.setColour(juce::Colours::white.withAlpha(0.4f));
        g.fillEllipse(rx - 1.2f, ry - 1.3f, 1.4f, 1.4f);
    };
    drawRivet(plate.getX() + 8.0f, plate.getCentreY());
    drawRivet(plate.getRight() - 8.0f, plate.getCentreY());

    auto text = plate.reduced(18.0f, 7.0f);
    g.setColour(juce::Colour(Palette::kChromeLight));
    g.setFont(juce::FontOptions(9.8f, juce::Font::bold));
    g.drawFittedText("AN1x VIRTUAL ANALOG", text.removeFromTop(14.0f).toNearestInt(), juce::Justification::centred, 1);

    g.setColour(juce::Colour(Palette::kAccentCyan).withAlpha(0.88f));
    g.setFont(juce::FontOptions(8.4f, juce::Font::bold));
    g.drawFittedText("H8/3002  |  DUAL YSS236", text.removeFromTop(13.0f).toNearestInt(), juce::Justification::centred, 1);

    g.setColour(juce::Colour(Palette::kSilkMuted).withAlpha(0.85f));
    g.setFont(juce::FontOptions(8.0f, juce::Font::bold));
    g.drawFittedText("10-VOICE PHYSICAL MODELING", text.removeFromTop(12.0f).toNearestInt(), juce::Justification::centred, 1);

    g.setColour(juce::Colour(Palette::kSilkMuted).withAlpha(0.55f));
    g.setFont(juce::FontOptions(7.6f, juce::Font::bold));
    g.drawFittedText("1997 YAMAHA  |  OPENAN1x", text.toNearestInt(), juce::Justification::centred, 1);
}

void OpenAN1xEditor::paint(juce::Graphics& g) {
    // 1. Metallic Cobalt Brushed-Aluminum Faceplate + Keybed + Side Cheeks + Studio Bar
    drawCobaltFaceplate(g);
    drawSideCheeks(g);
    drawTopStudioBar(g);

    // 2. Left Wing: Iconic Chrome AN1x Emblem
    drawLeftBrandEmblem(g);

    // 3. Center-Left: Control Matrix Header + Interactive Signal-Flow Silkscreen
    const int activeGroup = getActiveKnobGroupIndex();
    g.setColour(juce::Colour(Palette::kSilkBright));
    g.setFont(juce::FontOptions(10.5f, juce::Font::bold));
    g.drawText("CONTROL MATRIX", 236, 48, 170, 14, juce::Justification::centredLeft);

    g.setColour(juce::Colour(Palette::kAccentCyan));
    g.setFont(juce::FontOptions(9.5f, juce::Font::bold));
    g.drawText(juce::String("GROUP: ") + getKnobGroupTitle(activeGroup),
               420, 48, 208, 14, juce::Justification::centredRight);

    drawSignalFlowDiagram(g, signalFlowRect_, activeGroup);

    // Dynamic silkscreen labels + dark-glass 0..127 hardware readouts under all 8 knobs
    for (int i = 0; i < 8; ++i) {
        g.setColour(juce::Colour(Palette::kSilkBright).withAlpha(0.95f));
        g.setFont(juce::FontOptions(9.2f, juce::Font::bold));
        g.drawFittedText(getKnobParamLabel(activeGroup, i),
                         knobLabelRects_[size_t(i)].toNearestInt(),
                         juce::Justification::centred, 1);

        auto vr = knobValueRects_[size_t(i)];
        g.setColour(juce::Colour(0xFF070C16).withAlpha(0.88f));
        g.fillRoundedRectangle(vr, 3.0f);
        g.setColour(juce::Colour(0xFF2B4670));
        g.drawRoundedRectangle(vr, 3.0f, 0.75f);

        const int val127 = int(std::lround(knobs_[size_t(i)].getValue() * 127.0));
        g.setColour(juce::Colour(Palette::kAccentCyan).withAlpha(0.92f));
        g.setFont(juce::FontOptions(9.2f, juce::Font::bold));
        g.drawText(juce::String(val127), vr.toNearestInt(), juce::Justification::centred);
    }

    // Silkscreen Parameter Group Select bracket divider
    {
        const float y = 324.0f;
        g.setColour(juce::Colour(Palette::kSilkRule).withAlpha(0.45f));
        g.drawHorizontalLine(int(y), 236.0f, 344.0f);
        g.drawHorizontalLine(int(y), 520.0f, 628.0f);
        g.setColour(juce::Colour(Palette::kSilkMuted).withAlpha(0.90f));
        g.setFont(juce::FontOptions(8.4f, juce::Font::bold));
        g.drawText("PARAMETER GROUP SELECT", 344, 317, 176, 14, juce::Justification::centred);
    }

    // 4. Center-Right: YSS233 MDSP Effects Strip
    drawFxStatusStrip(g, fxStripRect_);

    // 5. Right Wing: Voice / Data Header + 3-Digit Voice Badge + Step Label + Hardware Plate
    g.setColour(juce::Colour(Palette::kSilkBright));
    g.setFont(juce::FontOptions(10.5f, juce::Font::bold));
    g.drawText("VOICE / DATA", 1016, 51, 104, 14, juce::Justification::centredLeft);
    g.setColour(juce::Colour(Palette::kSilkMuted).withAlpha(0.85f));
    g.setFont(juce::FontOptions(8.4f, juce::Font::bold));
    g.drawText("USER / FACTORY", 1016, 67, 104, 12, juce::Justification::centredLeft);

    drawVoiceNumberBadge(g, voiceBadgeRect_);

    g.setColour(juce::Colour(Palette::kSilkMuted).withAlpha(0.85f));
    g.setFont(juce::FontOptions(8.2f, juce::Font::bold));
    g.drawText("PROGRAM STEP", 1016, 301, 188, 12, juce::Justification::centred);

    drawHardwareSpecPlate(g, specPlateRect_);

    // 6. Drag-and-drop overlay highlight
    if (dragOver_) {
        g.setColour(juce::Colour(Palette::kAccentCyan).withAlpha(0.18f));
        g.fillAll();
        g.setColour(juce::Colour(Palette::kAccentCyan));
        g.drawRect(getLocalBounds().reduced(3), 3);
    }
}
