/* SPDX-License-Identifier: MPL-2.0 */
#include "PluginEditor.h"
#include <algorithm>
#include <cmath>

using SwitchId = openan1x::AN1xBoard::SwitchId;

namespace an1xui {

namespace {

// Verified against 1997 AN1x front panel & AN1xBoard::LedId ordering:
//   LedId indices: 0=PtLfo, 1=SyncFm, 2=Vco1, 3=Vco2, 4=MixVcf, 5=Vcf, 6=Vca, 7=Assign
struct GroupTileSpec {
    const char* label;
    SwitchId sw;
    int ledIndex;
    uint32_t bg;
    uint32_t ink;
};

static constexpr std::array<GroupTileSpec, 8> kGroupTiles = {{
    { "SYNC/FM", SwitchId::SyncFm, 1, Palette::kBandSyncBlue, Palette::kSilkWhite },
    { "PEG/LFO", SwitchId::PtLfo,  0, Palette::kBandDark,     Palette::kSilkWhite },
    { "VCO1",    SwitchId::Vco1,   2, Palette::kBandBlue,     Palette::kSilkWhite },
    { "VCO2",    SwitchId::Vco2,   3, Palette::kBandBlue,     Palette::kSilkWhite },
    { "VCF",     SwitchId::Vcf,    5, Palette::kBandTeal,     Palette::kSilkDark  },
    { "MIX/VCF", SwitchId::MixVcf, 4, Palette::kBandTeal,     Palette::kSilkDark  },
    { "VCA",     SwitchId::Vca,    6, Palette::kBandWhite,    Palette::kSilkDark  },
    { "ASSIGN",  SwitchId::Assign, 7, Palette::kBandGold,     Palette::kSilkDark  },
}};

// Authentic 64-parameter 1997 AN1x knob silkscreen matrix (8 knobs x 8 groups)
struct KnobCardLegend {
    const char* syncFm;  // Band 0 left  (ledIndex 1)
    const char* pegLfo;  // Band 0 right (ledIndex 0)
    const char* vco1;    // Band 1 left  (ledIndex 2)
    const char* vco2;    // Band 1 right (ledIndex 3)
    const char* vcf;     // Band 2 left  (ledIndex 5)
    const char* mixVcf;  // Band 2 right (ledIndex 4)
    const char* vca;     // Band 3 left  (ledIndex 6)
    const char* assign;  // Band 4 full  (ledIndex 7)
};

static constexpr std::array<KnobCardLegend, 8> kKnobLegends = {{
    { "Algorithm",        "PEG Decay",  "Wave",       "Wave",       "Attack",       "VCO1\nLevel",  "Attack",     "ASSIGN 1" },
    { "Sync Pitch",       "PEG Depth",  "Pitch",      "Pitch",      "Decay",        "VCO2\nLevel",  "Decay",      "ASSIGN 2" },
    { "Sync Pitch\nDepth","PEG Sw",     "Fine",       "Fine",       "Sustain",      "Ring\nMod",    "Sustain",    "ASSIGN 3" },
    { "Sync Pitch\nSrc",  "Port Time",  "Edge",       "Edge",       "Release",      "Noise\nLevel", "Release",    "ASSIGN 4" },
    { "Sync Pmod\nSw",    "LFO1 Wave",  "PW",         "PW",         "VCF\nCutoff",  "HPF",          "Feedback",   "ASSIGN 5" },
    { "FM Depth",         "LFO1 Spd",   "PWM\nDepth", "PWM\nDepth", "Resonance",    "VCF\nType",    "Volume",     "ASSIGN 6" },
    { "FM Src1",          "LFO1 Dly",   "PWM\nSrc",   "PWM\nSrc",   "FEG\nDepth",   "Fmod\nDepth",  "Amod Depth", "ASSIGN 7" },
    { "FM Src2",          "LFO2 Spd",   "Pmod\nDepth","Pmod\nDepth","Vel\nSens",    "Key\nTrack",   "Vel Sens",   "ASSIGN 8" },
}};

struct KeypadSpec {
    const char* keyLabel;
    const char* topLegend;
    const char* botLegend;
    SwitchId sw;
};

static constexpr std::array<KeypadSpec, 12> kKeypadSpecs = {{
    { "7", "VWX",    "",          SwitchId::Ten7  },
    { "8", "YZ\xE2\x90\xA3", "",          SwitchId::Ten8  },
    { "9", "OTHERS", "",          SwitchId::Ten9  },
    { "4", "MNO",    "",          SwitchId::Ten4  },
    { "5", "PQR",    "",          SwitchId::Ten5  },
    { "6", "STU",    "",          SwitchId::Ten6  },
    { "1", "DEF",    "",          SwitchId::Ten1  },
    { "2", "GHI",    "",          SwitchId::Ten2  },
    { "3", "JKL",    "",          SwitchId::Ten3  },
    { "0", "ABC",    "",          SwitchId::Ten0  },
    { "-", "",       "NO",        SwitchId::PgDec },
    { "+", "",       "YES/ENTER", SwitchId::PgInc },
}};

// Parameter names printed above the ten UP/DOWN switches, one row per EDIT ROTARY position
struct ParamGridCell {
    const char* group;
    const char* name;
};

static constexpr std::array<std::array<ParamGridCell, 10>, 6> kParamGrid = {{
    {{ { "Mode", "Poly" }, { "", "PortM" }, { "", "LFO Rst" }, { "Ctrl Matrix", "Set No" }, { "", "Param" },
       { "", "Source" }, { "", "Depth" }, { "Layer", "Pan" }, { "", "Separate" }, { "Unison", "Detune" } }},
    {{ { "", "Tempo" }, { "", "Split Pnt" }, { "Vari EF/EQ", "Param" }, { "", "Data" }, { "", "" },
       { "Dly/Rev EF", "Param" }, { "", "Data" }, { "EF", "Bypass" }, { "Name", "Cursor" }, { "", "Char" } }},
    {{ { "Track Common", "Trigger" }, { "", "LoopType" }, { "", "Length" }, { "", "Key Track" }, { "Track", "Track No" },
       { "", "Param" }, { "", "Scene Sw" }, { "Track Job", "Rec" }, { "", "Copy" }, { "", "Undo" } }},
    {{ { "Common", "Arp/SEQ" }, { "", "Type/No" }, { "", "KbdMode" }, { "", "Hold" }, { "", "SceneSw" },
       { "MIDI", "Ptn Tx Ch" }, { "Arpeggio", "Subdivide" }, { "Play EF", "Swing" }, { "", "Velocity" }, { "", "GateTime" } }},
    {{ { "Knob", "Event" }, { "", "1-8/9-16" }, { "", "Step Hold" }, { "Pattern", "Bank" }, { "", "No" },
       { "", "Base Unit" }, { "", "Length" }, { "", "LoopType" }, { "", "Ctrl No" }, { "SEQ", "Store" } }},
    {{ { "System", "MstrTune" }, { "", "Kbd Trans" }, { "", "Kbd Vel" }, { "MIDI", "Tx Ch" }, { "", "" },
       { "", "DeviceNo" }, { "", "Local" }, { "", "BulkDump" }, { "Ctrl", "Device" }, { "", "Ctrl No" } }},
}};

static constexpr std::array<float, 3> kZoomScales = { 0.75f, 1.00f, 1.25f };

} // namespace

// -----------------------------------------------------------------------------
// An1xPanel
// -----------------------------------------------------------------------------

An1xPanel::An1xPanel(OpenAN1xProcessor& proc)
    : processor_(proc),
      keyboard_(proc.keyboardState) {
    setLookAndFeel(&lookAndFeel_);
    buildMatteGrainTexture();

    // Top studio bar preset steppers & utilities
    prevVoiceBtn_ = std::make_unique<An1xButton>("<", An1xButton::Style::NavArrow);
    prevVoiceBtn_->setTooltip("Previous Voice (MIDI Program Change)");
    prevVoiceBtn_->onClick = [this] {
        if (!snap_.romLoaded) { openRomChooser(); return; }
        const int cur = processor_.getCurrentProgram();
        processor_.setCurrentProgram((cur + 127) % 128);
        syncFromProcessor();
    };
    addAndMakeVisible(*prevVoiceBtn_);

    nextVoiceBtn_ = std::make_unique<An1xButton>(">", An1xButton::Style::NavArrow);
    nextVoiceBtn_->setTooltip("Next Voice (MIDI Program Change)");
    nextVoiceBtn_->onClick = [this] {
        if (!snap_.romLoaded) { openRomChooser(); return; }
        const int cur = processor_.getCurrentProgram();
        processor_.setCurrentProgram((cur + 1) % 128);
        syncFromProcessor();
    };
    addAndMakeVisible(*nextVoiceBtn_);

    loadRomBtn_ = std::make_unique<An1xButton>("LOAD ROM", An1xButton::Style::UtilitySwitch);
    loadRomBtn_->setTooltip("Load AN1x v1.04 1 MB OS ROM (.bin, .zip, or .syx)");
    loadRomBtn_->onClick = [this] { openRomChooser(); };
    addAndMakeVisible(*loadRomBtn_);

    factoryBtn_ = std::make_unique<An1xButton>("FACTORY", An1xButton::Style::UtilitySwitch);
    factoryBtn_->setTooltip("Restore all 128 Factory Voices & Patterns into SRAM");
    factoryBtn_->onClick = [this] {
        juce::Component::SafePointer<An1xPanel> safeThis(this);
        juce::AlertWindow::showAsync(
            juce::MessageBoxOptions::makeOptionsOkCancel(juce::MessageBoxIconType::WarningIcon, "Restore Factory Set",
                                                         "Replace all 128 voices and patterns in SRAM with the factory set?",
                                                         "Restore", "Cancel", this),
            [safeThis](int result) {
                if (safeThis == nullptr || safeThis->shuttingDown_ || result != 1) return;
                safeThis->processor_.triggerFactoryReset();
                safeThis->syncFromProcessor();
            });
    };
    factoryBtn_->onRightClick = [] {}; // A menu click must not start the reset.
    addAndMakeVisible(*factoryBtn_);

    diagBtn_ = std::make_unique<An1xButton>("TEST", An1xButton::Style::UtilitySwitch);
    diagBtn_->setTooltip("Boot AN1x Factory Diagnostic Test Mode (0 + - + +)");
    diagBtn_->onClick = [this] { processor_.triggerDiagnosticMode(); syncFromProcessor(); };
    diagBtn_->onRightClick = [] {}; // A menu click must not start the test mode.
    addAndMakeVisible(*diagBtn_);

    chordBtn_ = std::make_unique<An1xButton>("CHORD", An1xButton::Style::UtilitySwitch);
    chordBtn_->setTooltip("Hold to audition an Am7 chord");
    chordBtn_->onStateChange = [this](bool down) { processor_.triggerAuditionChord(down); };
    addAndMakeVisible(*chordBtn_);

    fxToggleBtn_ = std::make_unique<An1xButton>("FX ON", An1xButton::Style::UtilitySwitch);
    fxToggleBtn_->setTooltip("Toggle YSS233 MDSP Stereo Effects (Variation, Delay, Reverb, EQ)");
    fxToggleBtn_->setActive(true);
    fxToggleBtn_->onClick = [this] { toggleMdspEffects(); };
    fxToggleBtn_->onRightClick = [this] { processor_.midiCc().showMenu("fx_enabled", *fxToggleBtn_); };
    addAndMakeVisible(*fxToggleBtn_);

    panicBtn_ = std::make_unique<An1xButton>("PANIC", An1xButton::Style::UtilitySwitch);
    panicBtn_->setTooltip("All Notes Off / Silence all 10 VOP3 voices");
    panicBtn_->onClick = [this] {
        releaseLatchedSwitches();
        processor_.sendAllNotesOff();
        syncFromProcessor();
    };
    addAndMakeVisible(*panicBtn_);

    static constexpr const char* kScaleLabels[3] = { "75%", "100%", "125%" };
    for (int i = 0; i < 3; ++i) {
        scaleBtns_[size_t(i)] = std::make_unique<An1xButton>(kScaleLabels[i], An1xButton::Style::ScalePill);
        scaleBtns_[size_t(i)]->setTooltip("Resize plugin window to " + juce::String(kScaleLabels[i]));
        scaleBtns_[size_t(i)]->onClick = [this, i] {
            if (onScaleRequest) onScaleRequest(kZoomScales[size_t(i)]);
        };
        addAndMakeVisible(*scaleBtns_[size_t(i)]);
    }
    scaleBtns_[1]->setActive(true);

    // Left Inlay: Authentic Recessed VOLUME Knob + SCENE 1/2 + CTRL Scene Morph
    masterSlider_.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    masterSlider_.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    masterSlider_.setDoubleClickReturnValue(true, 1.0);
    masterSlider_.onDoubleClickReset = [this] { processor_.midiCc().clearOverride("master_volume"); };
    masterSlider_.getProperties().set("drawTicks", true);
    masterSlider_.setTooltip("Master Output Volume");
    masterSlider_.addMouseListener(&knobHoverListener_, false);
    addAndMakeVisible(masterSlider_);
    masterAttach_ = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor_.apvts, "master_volume", masterSlider_);
    masterSlider_.onValueChange = [this] {
        if (masterSlider_.isMouseOverOrDragging()) notifySliderHover(&masterSlider_, true);
        repaint();
    };

    scene2Btn_ = std::make_unique<An1xButton>("2", An1xButton::Style::ScenePill);
    scene2Btn_->setTooltip("Scene 2 — secondary scene snapshot (Shift-click hold for Scene Load; right-click Scene Store/Swap)");
    scene2Btn_->setHoldable(true);
    scene2Btn_->onRightClick = [this] { openSceneActionsMenu(scene2Btn_.get()); };
    bindHardwareSwitch(scene2Btn_, SwitchId::Scene2);
    addAndMakeVisible(*scene2Btn_);

    sceneCtrlBtn_ = std::make_unique<An1xButton>("CTRL", An1xButton::Style::CtrlPill);
    sceneCtrlBtn_->setTooltip("Scene Control — press Scene 1 + Scene 2 simultaneously for Mod-Wheel Scene Morph (right-click Scene Store/Swap)");
    sceneCtrlBtn_->onClick = [this] {
        processor_.triggerSceneControlMorph();
        syncFromProcessor();
    };
    sceneCtrlBtn_->onRightClick = [this] { openSceneActionsMenu(sceneCtrlBtn_.get()); };
    addAndMakeVisible(*sceneCtrlBtn_);

    scene1Btn_ = std::make_unique<An1xButton>("1", An1xButton::Style::ScenePill);
    scene1Btn_->setTooltip("Scene 1 — primary scene snapshot (Shift-click hold for Scene Load; right-click Scene Store/Swap)");
    scene1Btn_->setHoldable(true);
    scene1Btn_->onRightClick = [this] { openSceneActionsMenu(scene1Btn_.get()); };
    bindHardwareSwitch(scene1Btn_, SwitchId::Scene1);
    addAndMakeVisible(*scene1Btn_);

    // 8 Control Matrix Knobs (attach APVTS before wiring onValueChange so lastMovedKnob_ is preserved)
    for (int i = 0; i < 8; ++i) {
        auto& k = knobs_[size_t(i)];
        k.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        k.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
        k.setDoubleClickReturnValue(true, 0.5);
        k.onDoubleClickReset = [this, i] { processor_.midiCc().clearOverride("knob_" + juce::String(i + 1)); };
        k.setTooltip("AN1x Control Knob " + juce::String(i + 1)
                     + " (10-bit ADC; Shift-click or Cmd/Ctrl-click previews parameter on LCD)");
        k.addMouseListener(&knobHoverListener_, false);
        k.onPushSwitch = [this, i] {
            lastMovedKnob_ = i;
            pulseHardwareSwitch(SwitchId(int(SwitchId::Knob1) + i));
        };
        addAndMakeVisible(k);
        knobAttachments_[size_t(i)] = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
            processor_.apvts, "knob_" + juce::String(i + 1), k);
        k.onValueChange = [this, i] {
            lastMovedKnob_ = i;
            processor_.setHardwareKnob(i, float(knobs_[size_t(i)].getValue()));
            if (knobs_[size_t(i)].isMouseOverOrDragging())
                notifySliderHover(&knobs_[size_t(i)], true);
            repaint();
        };
    }

    // 8 Color-Coded Knob Parameter Group Tiles + Transreflective Sage-Green LCD
    for (int i = 0; i < 8; ++i) {
        const auto& spec = kGroupTiles[size_t(i)];
        groupBtns_[size_t(i)] = std::make_unique<An1xButton>(spec.label, An1xButton::Style::GroupTile);
        groupBtns_[size_t(i)]->setTileColour(juce::Colour(spec.bg), juce::Colour(spec.ink));
        groupBtns_[size_t(i)]->setTooltip(juce::String("Knob Parameter Group: ") + spec.label);
        bindHardwareSwitch(groupBtns_[size_t(i)], spec.sw);
        addAndMakeVisible(*groupBtns_[size_t(i)]);
    }

    lcdView_.setTooltip("Click to browse all 128 AN1x Voices (or load OS ROM when standby)");
    lcdView_.onClick = [this] {
        if (!snap_.romLoaded) { openRomChooser(); return; }
        openPatchBrowser(&lcdView_);
    };
    addAndMakeVisible(lcdView_);

    // Center-right Program Change 4x3 Keypad + 2x2 Performance Switches
    for (int i = 0; i < 12; ++i) {
        const auto& kp = kKeypadSpecs[size_t(i)];
        keypadBtns_[size_t(i)] = std::make_unique<An1xButton>(kp.keyLabel,
                                                              An1xButton::Style::KeypadPill);
        keypadBtns_[size_t(i)]->setTooltip(
            kp.botLegend[0] != '\0'
                ? (juce::String("Program Change / Data ") + kp.keyLabel + " (" + kp.botLegend + ")")
                : (juce::String("Program Change Keypad ") + kp.keyLabel));
        bindHardwareSwitch(keypadBtns_[size_t(i)], kp.sw);
        addAndMakeVisible(*keypadBtns_[size_t(i)]);
    }

    portaBtn_ = std::make_unique<An1xButton>("", An1xButton::Style::PerfPill);
    portaBtn_->setTooltip("Portamento On/Off (Shift-click hold; right-click for PORTAMENTO + LAYER Demo Mode)");
    portaBtn_->setHoldable(true);
    portaBtn_->onRightClick = [this] { openPerfComboMenu(portaBtn_.get()); };
    bindHardwareSwitch(portaBtn_, SwitchId::Portamento);
    addAndMakeVisible(*portaBtn_);

    // Authentic 1997 AN1x hardware uses a brushed silver-grey keycap for LAYER
    layerBtn_ = std::make_unique<An1xButton>("", An1xButton::Style::PerfPillSilver);
    layerBtn_->setTooltip("Layer Mode: Single, Unison, Dual, Dual Unison, Split or Split Unison (Shift-click hold; right-click for Demo Mode)");
    layerBtn_->setHoldable(true);
    layerBtn_->onRightClick = [this] { openPerfComboMenu(layerBtn_.get()); };
    bindHardwareSwitch(layerBtn_, SwitchId::Layer);
    addAndMakeVisible(*layerBtn_);

    storeBtn_ = std::make_unique<An1xButton>("", An1xButton::Style::PerfPill);
    storeBtn_->setTooltip("Store Voice to Battery-Backed SRAM (Shift-click hold + SCENE 1/2 for Scene Store)");
    storeBtn_->setHoldable(true);
    bindHardwareSwitch(storeBtn_, SwitchId::Store);
    storeBtn_->onRightClick = [] {}; // A menu click must not start a store job.
    addAndMakeVisible(*storeBtn_);

    arpSeqBtn_ = std::make_unique<An1xButton>("", An1xButton::Style::PerfPill);
    arpSeqBtn_->setTooltip("Arpeggiator / 16-Step Sequencer On/Off");
    bindHardwareSwitch(arpSeqBtn_, SwitchId::ArpSeq);
    for (int i = 0; i < 10; ++i) {
        auto& up = paramUpBtns_[size_t(i)];
        auto& down = paramDownBtns_[size_t(i)];
        up = std::make_unique<An1xButton>("", An1xButton::Style::PerfPill);
        down = std::make_unique<An1xButton>("", An1xButton::Style::PerfPill);
        up->setTooltip("Parameter " + juce::String(i + 1) + " UP (the first press shows the value)");
        down->setTooltip("Parameter " + juce::String(i + 1) + " DOWN (the first press shows the value)");
        bindHardwareSwitch(up, SwitchId(int(SwitchId::ParamUp1) + i));
        bindHardwareSwitch(down, SwitchId(int(SwitchId::ParamDown1) + i));
        addAndMakeVisible(*up);
        addAndMakeVisible(*down);
    }
    addAndMakeVisible(*arpSeqBtn_);

    // Far-right Interactive 6-Position Edit Rotary Selector (latching wafer switch)
    editRotary_.onSelect = [this](int pos) {
        processor_.setEditRotaryPosition(pos);
        syncFromProcessor();
    };
    addAndMakeVisible(editRotary_);

    // Analog Unison Ensemble module
    unisonOnBtn_ = std::make_unique<An1xButton>("UNISON", An1xButton::Style::UtilitySwitch);
    unisonOnBtn_->setTooltip("Toggle the Analog Unison Ensemble (right-click the model button for Body & Vintage options)");
    unisonOnBtn_->onClick = [this] {
        if (auto* p = processor_.apvts.getParameter("openam_unison_on")) {
            p->setValueNotifyingHost(p->getValue() > 0.5f ? 0.0f : 1.0f);
            syncFromProcessor();
        }
    };
    unisonOnBtn_->onRightClick = [this] { processor_.midiCc().showMenu("openam_unison_on", *unisonOnBtn_); };
    addAndMakeVisible(*unisonOnBtn_);

    unisonModelBtn_ = std::make_unique<An1xButton>("ANALOG 60%", An1xButton::Style::UtilitySwitch);
    unisonModelBtn_->setTooltip("Unison Circuit Model (left-click cycle Classic / Analog 60% / Analog Full, right-click Body & Vintage menu)");
    unisonModelBtn_->onClick = [this] {
        if (auto* p = dynamic_cast<juce::AudioParameterChoice*>(processor_.apvts.getParameter("openam_unison_model"))) {
            const int next = (p->getIndex() + 1) % 3;
            p->setValueNotifyingHost(p->convertTo0to1(static_cast<float>(next)));
            syncFromProcessor();
        }
    };
    unisonModelBtn_->onRightClick = [this] { openUnisonModelMenu(); };
    addAndMakeVisible(*unisonModelBtn_);

    auto initUnisonRotary = [this](MenuClickGuardSlider& s, double defVal, const char* paramId, const char* tip) {
        s.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        s.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
        s.setDoubleClickReturnValue(true, defVal);
        s.onDoubleClickReset = [this, paramId] { processor_.midiCc().clearOverride(paramId); };
        s.setTooltip(tip);
        s.addMouseListener(&knobHoverListener_, false);
        addAndMakeVisible(s);
    };
    initUnisonRotary(unisonVoicesSlider_, 4.0, "openam_unison_voices", "Analog Unison Voices (2..12 stacked stereo cards)");
    initUnisonRotary(unisonDetuneSlider_, 14.0, "openam_unison_detune", "Analog Unison Detune (0..50 cents)");
    initUnisonRotary(unisonSpreadSlider_, 75.0, "openam_unison_spread", "Analog Unison Stereo Spread (0..100%)");
    unisonVoicesAttach_ = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor_.apvts, "openam_unison_voices", unisonVoicesSlider_);
    unisonDetuneAttach_ = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor_.apvts, "openam_unison_detune", unisonDetuneSlider_);
    unisonSpreadAttach_ = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor_.apvts, "openam_unison_spread", unisonSpreadSlider_);
    unisonVoicesSlider_.onValueChange = [this] {
        if (unisonVoicesSlider_.isMouseOverOrDragging()) notifySliderHover(&unisonVoicesSlider_, true);
        repaint();
    };
    unisonDetuneSlider_.onValueChange = [this] {
        if (unisonDetuneSlider_.isMouseOverOrDragging()) notifySliderHover(&unisonDetuneSlider_, true);
        repaint();
    };
    unisonSpreadSlider_.onValueChange = [this] {
        if (unisonSpreadSlider_.isMouseOverOrDragging()) notifySliderHover(&unisonSpreadSlider_, true);
        repaint();
    };

    // Bottom-left authentic performance wing + 61-key synthesizer keybed
    pitchWheel_.setTooltip("Pitch Bend Wheel (spring-return to center)");
    modWheel_.setTooltip("Modulation Wheel (MIDI CC 1 / Scene Morph — drag or scroll)");
    pitchWheel_.onChange = [this](float v) { processor_.setPitchBendWheel(v); };
    modWheel_.onChange   = [this](float v) { processor_.setModWheel(v); };
    ribbon_.onTouch      = [this](float x, float z, bool t) { processor_.setRibbonController(x, z, t); };
    modWheel_.onRightClick = [this] { processor_.midiCc().showMenu("mod_wheel", modWheel_); };
    modWheel_.onDoubleClickReset = [this] { processor_.midiCc().clearOverride("mod_wheel"); };
    ribbon_.onRightClick   = [this] { processor_.midiCc().showMenu({ "ribbon_x", "ribbon_z" }, ribbon_); };
    addAndMakeVisible(ribbon_);
    addAndMakeVisible(pitchWheel_);
    addAndMakeVisible(modWheel_);
    addAndMakeVisible(keyboard_);

    setSize(kWidth, kHeight);
    syncFromProcessor();
}

An1xPanel::~An1xPanel() {
    shuttingDown_ = true;
    juce::PopupMenu::dismissAllActiveMenus();
    fileChooser_.reset();
    masterSlider_.removeMouseListener(&knobHoverListener_);
    for (auto& k : knobs_) k.removeMouseListener(&knobHoverListener_);
    unisonVoicesSlider_.removeMouseListener(&knobHoverListener_);
    unisonDetuneSlider_.removeMouseListener(&knobHoverListener_);
    unisonSpreadSlider_.removeMouseListener(&knobHoverListener_);
    setLookAndFeel(nullptr);
}

void An1xPanel::buildMatteGrainTexture() {
    // Deterministic micro-matte grain tile cached once so paint() does zero per-frame allocations
    constexpr int kTile = 128;
    matteGrain_ = juce::Image(juce::Image::ARGB, kTile, kTile, true);
    uint32_t state = 0x1997A11Eu;
    for (int y = 0; y < kTile; ++y) {
        for (int x = 0; x < kTile; ++x) {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            const uint8_t b = uint8_t(state & 0xFFu);
            const bool light = (b & 1u) != 0;
            const uint8_t alpha = uint8_t(3u + (b >> 5));
            matteGrain_.setPixelAt(x, y, light ? juce::Colour::fromRGBA(255, 255, 255, alpha)
                                               : juce::Colour::fromRGBA(0, 0, 0, alpha));
        }
    }
}

void An1xPanel::pulseHardwareSwitch(SwitchId sw) {
    processor_.setPanelSwitch(sw, true);
    processor_.setPanelSwitch(sw, false);
    syncFromProcessor();
}

void An1xPanel::releaseLatchedSwitches() {
    for (An1xButton* btn : { scene1Btn_.get(), scene2Btn_.get(), portaBtn_.get(), layerBtn_.get(), storeBtn_.get() }) {
        if (btn != nullptr && btn->isLatched())
            btn->setLatched(false, true);
    }
}

void An1xPanel::releasePerformanceControls() {
    keyboard_.releaseMouseNote();
    pitchWheel_.releaseDrag();
    ribbon_.releaseTouch();
    releaseLatchedSwitches();
}

void An1xPanel::bindHardwareSwitch(std::unique_ptr<An1xButton>& btn, SwitchId sw) {
    btn->onStateChange = [this, sw](bool down) {
        processor_.setPanelSwitch(sw, down);
        if (!shuttingDown_) syncFromProcessor();
    };
}

void An1xPanel::toggleMdspEffects() {
    auto* param = processor_.apvts.getParameter("fx_enabled");
    if (param == nullptr) return;
    param->setValueNotifyingHost(param->getValue() > 0.5f ? 0.0f : 1.0f);
    syncFromProcessor();
}

void An1xPanel::setCurrentScale(float scale) {
    for (int i = 0; i < 3; ++i) {
        scaleBtns_[size_t(i)]->setActive(std::fabs(scale - kZoomScales[size_t(i)]) < 0.04f);
    }
}

void An1xPanel::resized() {
    // Top Studio Utility Bar (y = 0..38)
    presetBarRect_ = { 126.0f, 6.0f, 228.0f, 26.0f };
    prevVoiceBtn_->setBounds(306, 7, 22, 24);
    nextVoiceBtn_->setBounds(330, 7, 22, 24);

    scopeRect_  = { 368.0f, 5.0f, 138.0f, 28.0f };
    voicesRect_ = { 516.0f, 5.0f, 132.0f, 28.0f };
    meterRect_  = { 658.0f, 5.0f, 158.0f, 28.0f };

    int ux = 830;
    const int uy = 7, uh = 24, ug = 6;
    loadRomBtn_->setBounds(ux, uy, 72, uh);   ux += 72 + ug;
    factoryBtn_->setBounds(ux, uy, 62, uh);   ux += 62 + ug;
    diagBtn_->setBounds(ux, uy, 46, uh);      ux += 46 + ug;
    chordBtn_->setBounds(ux, uy, 54, uh);     ux += 54 + ug;
    fxToggleBtn_->setBounds(ux, uy, 54, uh);  ux += 54 + ug;
    panicBtn_->setBounds(ux, uy, 50, uh);

    for (int i = 0; i < 3; ++i) {
        scaleBtns_[size_t(i)]->setBounds(1218 + i * 37, 7, 34, 24);
    }

    // Zone A1: Left Vertical Column - VOLUME + SCENE 2 / CTRL / SCENE 1
    masterSlider_.setBounds(46, 98, 58, 58);
    scene2Btn_->setBounds(58, 222, 34, 18);
    sceneCtrlBtn_->setBounds(66, 248, 36, 15);
    scene1Btn_->setBounds(58, 271, 34, 18);

    // Zone A2: 2x4 Control Matrix Knobs on 4-Color Banded Cards (104 x 128 each)
    const int cardStartX = 122;
    const int cardW = 104, cardH = 128, cardGx = 5;
    const int cardRowY[2] = { 72, 206 };
    for (int row = 0; row < 2; ++row) {
        for (int col = 0; col < 4; ++col) {
            const int idx = row * 4 + col;
            const int cx = cardStartX + col * (cardW + cardGx);
            const int cy = cardRowY[row];
            knobCardRects_[size_t(idx)] = { float(cx), float(cy), float(cardW), float(cardH) };
            knobs_[size_t(idx)].setBounds(cx + 31, cy + 36, 42, 42);
        }
    }

    // Zone B: Unified Matte-Black Bezel flush with top/bottom of Knob Cards (y = 72..334)
    const int tileX = 572, tileY = 97, tileW = 66, tileH = 40, tileGx = 6, tileGy = 6;
    for (int i = 0; i < 8; ++i) {
        const int r = i / 2;
        const int c = i % 2;
        groupBtns_[size_t(i)]->setBounds(tileX + c * (tileW + tileGx), tileY + r * (tileH + tileGy), tileW, tileH);
    }
    // Authentic wide-landscape sage-green AN1x LCD balanced beside 4x2 group tiles + full-width MDSP bar below
    lcdView_.setBounds(718, 110, 188, 148);
    mdspStripRect_ = { 572.0f, 284.0f, 334.0f, 40.0f };

    // Zone C: Center-Right Program Change 4x3 Keypad + 2x2 Performance Keys
    const int kpX = 926, kpY = 103, kpW = 46, kpH = 22, kpGx = 9, kpGy = 13;
    for (int i = 0; i < 12; ++i) {
        const int r = i / 3;
        const int c = i % 3;
        keypadBtns_[size_t(i)]->setBounds(kpX + c * (kpW + kpGx), kpY + r * (kpH + kpGy), kpW, kpH);
    }

    portaBtn_->setBounds(926, 268, 72, 20);
    layerBtn_->setBounds(1010, 268, 72, 20);
    storeBtn_->setBounds(926, 306, 72, 20);
    arpSeqBtn_->setBounds(1010, 306, 72, 20);
    for (int i = 0; i < 10; ++i) {
        paramUpBtns_[size_t(i)]->setBounds(46 + i * 50, 356, 36, 15);
        paramDownBtns_[size_t(i)]->setBounds(46 + i * 50, 374, 36, 15);
    }

    // Zone D: Far-Right 6-Position Edit Rotary Selector + Interactive Signal Flow Schematic
    editRotary_.setBounds(1096, 106, 218, 100);
    schematicRect_ = { 1096.0f, 214.0f, 218.0f, 122.0f };

    // Analog Unison Ensemble Hardware Strip (aligned directly beneath Display Bezel + Keypad)
    unisonBoxRect_ = { 562.0f, 346.0f, 520.0f, 42.0f };
    unisonOnBtn_->setBounds(658, 355, 62, 24);
    unisonModelBtn_->setBounds(726, 355, 86, 24);
    unisonVoicesSlider_.setBounds(824, 351, 32, 32);
    unisonDetuneSlider_.setBounds(908, 351, 32, 32);
    unisonSpreadSlider_.setBounds(996, 351, 32, 32);

    // Bottom Deck: Authentic Left Cheek Bay (Beveled Ribbon + Symmetric Pitch/Mod Wheels) + 61-Key Keyboard
    ribbon_.setBounds(28, 378 + kDeckShiftY, 150, 44);
    pitchWheel_.setBounds(35, 430 + kDeckShiftY, 64, 152);
    modWheel_.setBounds(107, 430 + kDeckShiftY, 64, 152);
    keyboard_.setBounds(194, 376 + kDeckShiftY, kWidth - 220, 214);
}

std::vector<juce::Rectangle<int>> An1xPanel::getInteractiveChildBounds() const {
    std::vector<juce::Rectangle<int>> out;
    auto push = [&](const juce::Component& c) { out.push_back(c.getBounds()); };
    push(*prevVoiceBtn_); push(*nextVoiceBtn_);
    push(*loadRomBtn_); push(*factoryBtn_); push(*diagBtn_);
    push(*chordBtn_); push(*fxToggleBtn_); push(*panicBtn_);
    for (const auto& s : scaleBtns_) push(*s);
    push(masterSlider_); push(*scene1Btn_); push(*scene2Btn_); push(*sceneCtrlBtn_);
    for (const auto& k : knobs_) push(k);
    for (const auto& b : groupBtns_) push(*b);
    push(lcdView_);
    for (const auto& b : keypadBtns_) push(*b);
    push(*portaBtn_); push(*layerBtn_); push(*storeBtn_); push(*arpSeqBtn_);
    for (const auto& b : paramUpBtns_) push(*b);
    for (const auto& b : paramDownBtns_) push(*b);
    push(editRotary_);
    push(*unisonOnBtn_); push(*unisonModelBtn_);
    push(unisonVoicesSlider_); push(unisonDetuneSlider_); push(unisonSpreadSlider_);
    push(ribbon_); push(pitchWheel_); push(modWheel_); push(keyboard_);
    return out;
}

int An1xPanel::getActiveKnobGroupIndex() const {
    if (!snap_.romLoaded) return -1;
    for (int i = 0; i < 8; ++i) {
        if (snap_.ledKnobGroup[size_t(i)]) return i;
    }
    return 5; // Default VCF when loaded
}

bool An1xPanel::snapshotDiffersForPaint(const OpenAN1xProcessor::UiSnapshot& a,
                                        const OpenAN1xProcessor::UiSnapshot& b) const {
    if (a.romLoaded != b.romLoaded || a.dualVop3 != b.dualVop3 || a.displayOn != b.displayOn ||
        a.currentVoice != b.currentVoice || a.currentVoiceName != b.currentVoiceName ||
        a.lcdText != b.lcdText || a.statusToast != b.statusToast ||
        a.ledScene1 != b.ledScene1 || a.ledScene2 != b.ledScene2 ||
        a.ledKnobGroup != b.ledKnobGroup || a.editRotaryPos != b.editRotaryPos ||
        a.variType != b.variType || a.variWet != b.variWet ||
        a.delayLvl != b.delayLvl || a.revLvl != b.revLvl) {
        return true;
    }
    if (std::fabs(a.peakL - b.peakL) > 1e-3f || std::fabs(a.peakR - b.peakR) > 1e-3f) return true;
    for (size_t i = 0; i < a.voiceLevels.size(); ++i) {
        if (std::fabs(a.voiceLevels[i] - b.voiceLevels[i]) > 2e-3f) return true;
    }
    for (size_t i = 0; i < a.scope.size(); i += 4) {
        if (std::fabs(a.scope[i] - b.scope[i]) > 2e-3f) return true;
    }
    return false;
}

void An1xPanel::applySnapshotToControls(float activeKnobNorm) {
    AN1xLcdView::State ls;
    ls.text           = snap_.lcdText;
    ls.cgram          = snap_.cgram;
    ls.displayOn      = snap_.displayOn;
    ls.romLoaded      = snap_.romLoaded;
    ls.scene1         = snap_.ledScene1;
    ls.scene2         = snap_.ledScene2;
    ls.dualVop3       = snap_.dualVop3;
    ls.fxActive       = fxActive_;
    ls.voiceNum       = snap_.currentVoice;
    ls.activeKnobNorm = activeKnobNorm;
    ls.toast          = snap_.statusToast;
    lcdView_.setState(ls);

    for (int i = 0; i < 8; ++i) {
        const int ledIdx = kGroupTiles[size_t(i)].ledIndex;
        groupBtns_[size_t(i)]->setLedLit(snap_.ledKnobGroup[size_t(ledIdx)]);
    }

    loadRomBtn_->setPromptHighlight(!snap_.romLoaded);
    sceneCtrlBtn_->setActive(snap_.romLoaded && snap_.ledScene1 && snap_.ledScene2);
    editRotary_.setSelectedIndex(snap_.editRotaryPos, false);
    fxToggleBtn_->setLabel(fxActive_ ? "FX ON" : "FX OFF");
    fxToggleBtn_->setActive(fxActive_);

    static constexpr const char* kModelNames[3] = { "CLASSIC", "ANALOG 60%", "ANALOG FULL" };
    unisonOnBtn_->setActive(unisonOn_);
    unisonModelBtn_->setLabel(kModelNames[std::clamp(unisonModel_, 0, 2)]);
    unisonModelBtn_->setActive(unisonOn_ && unisonModel_ > 0);
}

void An1xPanel::syncFromProcessor() {
    if (previewOverride_) return;
    const auto nextSnap = processor_.getUiSnapshot();
    const bool nextFx = processor_.midiCc().valueFor(processor_.apvts.getRawParameterValue("fx_enabled")) > 0.5f;
    bool controlsMoved = false;
    if (!masterSlider_.isMouseButtonDown()) {
        const float effMaster = processor_.midiCc().valueFor(processor_.apvts.getRawParameterValue("master_volume"));
        if (std::fabs(static_cast<float>(masterSlider_.getValue()) - effMaster) > 0.002f) {
            masterSlider_.setValue(effMaster, juce::dontSendNotification);
            controlsMoved = true;
        }
    }
    for (int i = 0; i < 8; ++i) {
        auto& k = knobs_[static_cast<size_t>(i)];
        if (k.isMouseButtonDown()) continue;
        const float eff = processor_.midiCc().valueFor(processor_.apvts.getRawParameterValue("knob_" + juce::String(i + 1)));
        if (std::fabs(static_cast<float>(k.getValue()) - eff) > 0.002f) {
            k.setValue(eff, juce::dontSendNotification);
            controlsMoved = true;
        }
    }
    if (!pitchWheel_.isDragging() && std::fabs(pitchWheel_.getValue() - nextSnap.pitchBend) > 0.002f)
        pitchWheel_.setValue(nextSnap.pitchBend, false);
    if (!modWheel_.isDragging() && std::fabs(modWheel_.getValue() - nextSnap.modWheel) > 0.002f)
        modWheel_.setValue(nextSnap.modWheel, false);
    if (!ribbon_.isTouched())
        ribbon_.setState(nextSnap.ribbonX, nextSnap.ribbonZ, nextSnap.ribbonTouched);

    const bool nextUniOn = processor_.midiCc().valueFor(processor_.apvts.getRawParameterValue("openam_unison_on")) > 0.5f;
    const int nextUniModel = std::clamp(int(std::lround(processor_.midiCc().valueFor(processor_.apvts.getRawParameterValue("openam_unison_model")))), 0, 2);
    const int nextUniVoices = std::clamp(int(std::lround(processor_.midiCc().valueFor(processor_.apvts.getRawParameterValue("openam_unison_voices")))), 2, 12);
    const float nextUniDet = std::clamp(processor_.midiCc().valueFor(processor_.apvts.getRawParameterValue("openam_unison_detune")), 0.0f, 50.0f);
    const float nextUniSpr = std::clamp(processor_.midiCc().valueFor(processor_.apvts.getRawParameterValue("openam_unison_spread")), 0.0f, 100.0f);
    if (!unisonVoicesSlider_.isMouseButtonDown() && std::fabs(float(unisonVoicesSlider_.getValue()) - float(nextUniVoices)) > 0.01f) {
        unisonVoicesSlider_.setValue(nextUniVoices, juce::dontSendNotification);
        controlsMoved = true;
    }
    if (!unisonDetuneSlider_.isMouseButtonDown() && std::fabs(float(unisonDetuneSlider_.getValue()) - nextUniDet) > 0.05f) {
        unisonDetuneSlider_.setValue(nextUniDet, juce::dontSendNotification);
        controlsMoved = true;
    }
    if (!unisonSpreadSlider_.isMouseButtonDown() && std::fabs(float(unisonSpreadSlider_.getValue()) - nextUniSpr) > 0.05f) {
        unisonSpreadSlider_.setValue(nextUniSpr, juce::dontSendNotification);
        controlsMoved = true;
    }

    const bool unisonChanged = (nextUniOn != unisonOn_) || (nextUniModel != unisonModel_)
                               || (nextUniVoices != unisonVoices_)
                               || (std::fabs(nextUniDet - unisonDetune_) > 0.05f)
                               || (std::fabs(nextUniSpr - unisonSpread_) > 0.05f);
    unisonOn_ = nextUniOn;
    unisonModel_ = nextUniModel;
    unisonVoices_ = nextUniVoices;
    unisonDetune_ = nextUniDet;
    unisonSpread_ = nextUniSpr;

    const bool panelChanged = !hasSyncedOnce_ || controlsMoved || unisonChanged || (nextFx != fxActive_) || snapshotDiffersForPaint(snap_, nextSnap);
    snap_ = nextSnap;
    fxActive_ = nextFx;
    hasSyncedOnce_ = true;

    const float activeKnob = float(knobs_[size_t(std::clamp(lastMovedKnob_, 0, 7))].getValue());
    applySnapshotToControls(activeKnob);
    if (panelChanged) repaint();
}

void An1xPanel::applyPreviewSnapshot(const OpenAN1xProcessor::UiSnapshot& snap,
                                     const std::array<float, 8>& knobValues) {
    previewOverride_ = true;
    snap_ = snap;
    fxActive_ = true;
    for (int i = 0; i < 8; ++i) {
        knobs_[size_t(i)].setValue(knobValues[size_t(i)], juce::dontSendNotification);
    }
    masterSlider_.setValue(0.92, juce::dontSendNotification);
    applySnapshotToControls(knobValues[5]);
    repaint();
}

int An1xPanel::hitTestSchematicStage(juce::Point<float> p) const {
    if (!schematicRect_.contains(p)) return -1;
    const auto r = schematicRect_;
    const auto ctrlZone = juce::Rectangle<float>(r.getX(), r.getY(), r.getWidth(), 34.0f);
    if (ctrlZone.contains(p)) return 0; // CTRL / PEG / LFO

    const float boxY = r.getY() + 38.0f;
    const float boxH = 66.0f;
    if (juce::Rectangle<float>(r.getX(),          boxY, 52.0f, boxH).contains(p)) return 1; // VCO
    if (juce::Rectangle<float>(r.getX() + 57.0f,  boxY, 55.0f, boxH).contains(p)) return 2; // MIX/VCF
    if (juce::Rectangle<float>(r.getX() + 117.0f, boxY, 44.0f, boxH).contains(p)) return 3; // VCA
    if (juce::Rectangle<float>(r.getX() + 166.0f, boxY, 52.0f, boxH).contains(p)) return 4; // EFFECT
    return -1;
}

void An1xPanel::mouseMove(const juce::MouseEvent& e) {
    const bool inPreset = presetBarRect_.withTrimmedRight(52.0f).contains(e.position);
    const bool inMdsp   = mdspStripRect_.contains(e.position);
    const int stage     = hitTestSchematicStage(e.position);
    const bool clickable = inPreset || inMdsp || (stage >= 0);
    setMouseCursor(clickable ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    if (inPreset == hoverPresetBar_ && inMdsp == hoverMdspStrip_ && stage == hoverSchematicStage_) return;
    hoverPresetBar_ = inPreset;
    hoverMdspStrip_ = inMdsp;
    hoverSchematicStage_ = stage;
    repaint();
}

void An1xPanel::mouseExit(const juce::MouseEvent&) {
    if (!hoverPresetBar_ && !hoverMdspStrip_ && hoverSchematicStage_ < 0) return;
    hoverPresetBar_ = false;
    hoverMdspStrip_ = false;
    hoverSchematicStage_ = -1;
    setMouseCursor(juce::MouseCursor::NormalCursor);
    repaint();
}

void An1xPanel::mouseDown(const juce::MouseEvent& e) {
    const bool fxZone = mdspStripRect_.contains(e.position) || hitTestSchematicStage(e.position) == 4;
    if (fxZone && (e.mods.isPopupMenu() || e.mods.isAltDown())) {
        processor_.midiCc().showMenu("fx_enabled", *this, localAreaToGlobal(juce::Rectangle<int>(e.x, e.y, 1, 1)));
        return;
    }
    if (e.mods.isPopupMenu() || e.mods.isAltDown() || e.mods.isMiddleButtonDown())
        return;
    const auto presetClickArea = presetBarRect_.withTrimmedRight(52.0f);
    if (presetClickArea.contains(e.position)) {
        if (snap_.romLoaded) { openPatchBrowser(this, presetClickArea.toNearestInt()); return; }
        openRomChooser();
        return;
    }
    if (mdspStripRect_.contains(e.position)) {
        if (!snap_.romLoaded) { openRomChooser(); return; }
        toggleMdspEffects();
        return;
    }
    for (int idx = 0; idx < 8; ++idx) {
        const auto& card = knobCardRects_[size_t(idx)];
        if (!card.contains(e.position) || knobs_[size_t(idx)].getBounds().toFloat().contains(e.position))
            continue;
        const float relY = e.position.y - card.getY();
        const bool rightHalf = (e.position.x - card.getX()) >= card.getWidth() * 0.5f;
        const SwitchId targetGroup = (relY < 24.5f)  ? (rightHalf ? SwitchId::PtLfo : SwitchId::SyncFm)
                                   : (relY < 50.5f)  ? (rightHalf ? SwitchId::Vco2  : SwitchId::Vco1)
                                   : (relY < 81.0f)  ? (rightHalf ? SwitchId::MixVcf : SwitchId::Vcf)
                                   : (relY < 103.0f && !rightHalf) ? SwitchId::Vca
                                                                   : SwitchId::Assign;
        lastMovedKnob_ = idx;
        pulseHardwareSwitch(targetGroup);
        pulseHardwareSwitch(SwitchId(int(SwitchId::Knob1) + idx));
        return;
    }
    const int stage = hitTestSchematicStage(e.position);
    if (stage < 0) return;
    if (stage == 4) {
        toggleMdspEffects();
        return;
    }
    const int cur = getActiveKnobGroupIndex();
    if (stage == 0) { pulseHardwareSwitch(SwitchId::PtLfo); return; }
    if (stage == 1) {
        const SwitchId next = (cur == 2) ? SwitchId::Vco2
                            : (cur == 3) ? SwitchId::SyncFm : SwitchId::Vco1;
        pulseHardwareSwitch(next);
        return;
    }
    if (stage == 2) {
        pulseHardwareSwitch(cur == 5 ? SwitchId::MixVcf : SwitchId::Vcf);
        return;
    }
    if (stage == 3) { pulseHardwareSwitch(SwitchId::Vca); }
}

void An1xPanel::openRomChooser() {
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Select AN1x v1.04 OS ROM (.bin or .zip)",
        juce::File::getSpecialLocation(juce::File::userHomeDirectory).getChildFile("Downloads"),
        "*.bin;*.zip;*.rom;*.syx");

    juce::Component::SafePointer<An1xPanel> safeThis(this);
    fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [safeThis](const juce::FileChooser& fc) {
            if (safeThis == nullptr || safeThis->shuttingDown_) return;
            const auto f = fc.getResult();
            if (!f.existsAsFile()) return;
            if (f.hasFileExtension(".syx")) {
                safeThis->processor_.loadSysexFromFile(f);
            }
            if (!f.hasFileExtension(".syx")) {
                safeThis->processor_.loadRomFromFile(f, true);
            }
            safeThis->previewOverride_ = false;
            safeThis->syncFromProcessor();
        });
}

juce::PopupMenu::Options An1xPanel::makePatchBrowserOptions(juce::Component* target,
                                                            juce::Rectangle<int> localAnchor) const {
    auto* self = const_cast<An1xPanel*>(this);
    auto* effTarget = (target != nullptr) ? target : self;
    auto opts = juce::PopupMenu::Options()
        .withTargetComponent(effTarget)
        .withDeletionCheck(*self);
    if (!localAnchor.isEmpty()) {
        opts = opts.withTargetScreenArea(localAreaToGlobal(localAnchor));
    } else if (effTarget != self) {
        opts = opts.withTargetScreenArea(effTarget->localAreaToGlobal(effTarget->getLocalBounds()));
    }
    return opts;
}

void An1xPanel::openUnisonModelMenu() {
    const int curModel = std::clamp(int(std::lround(processor_.midiCc().valueFor("openam_unison_model"))), 0, 2);
    const bool bodyOn = processor_.midiCc().valueFor("openam_unison_body") > 0.5f;
    const bool vintOn = processor_.midiCc().valueFor("openam_unison_vintage") > 0.5f;

    juce::PopupMenu menu;
    menu.setLookAndFeel(&lookAndFeel_);
    menu.addSectionHeader("ANALOG UNISON CIRCUIT");
    menu.addItem(1, "Classic (Clean Digital Stack)", true, curModel == 0);
    menu.addItem(2, "Analog 60% (Warm Ensemble)", true, curModel == 1);
    menu.addItem(3, "Analog Full (Wide Vintage Drift)", true, curModel == 2);
    menu.addSeparator();
    menu.addItem(10, "ZDF Body Center Anchor", curModel > 0, bodyOn);
    menu.addItem(11, "Per-Card Vintage Drift & Trim", curModel > 0, vintOn);
    menu.addSeparator();
    menu.addItem(12, "Lock / MIDI CC...");

    juce::Component::SafePointer<An1xPanel> safeThis(this);
    menu.showMenuAsync(makePatchBrowserOptions(unisonModelBtn_.get()).withTargetComponent(unisonModelBtn_.get()),
        [safeThis](int res) {
            if (safeThis == nullptr || safeThis->shuttingDown_ || res == 0) return;
            if (res == 12) {
                safeThis->processor_.midiCc().showMenu(
                    { "openam_unison_model", "openam_unison_body", "openam_unison_vintage" }, *safeThis->unisonModelBtn_);
                return;
            }
            if (res >= 1 && res <= 3) {
                if (auto* p = dynamic_cast<juce::AudioParameterChoice*>(safeThis->processor_.apvts.getParameter("openam_unison_model")))
                    p->setValueNotifyingHost(p->convertTo0to1(static_cast<float>(res - 1)));
            }
            if (res == 10) {
                if (auto* p = safeThis->processor_.apvts.getParameter("openam_unison_body"))
                    p->setValueNotifyingHost(p->getValue() > 0.5f ? 0.0f : 1.0f);
            }
            if (res == 11) {
                if (auto* p = safeThis->processor_.apvts.getParameter("openam_unison_vintage"))
                    p->setValueNotifyingHost(p->getValue() > 0.5f ? 0.0f : 1.0f);
            }
            safeThis->syncFromProcessor();
        });
}

void An1xPanel::openSceneActionsMenu(juce::Component* anchor) {
    juce::PopupMenu menu;
    menu.setLookAndFeel(&lookAndFeel_);
    menu.addSectionHeader("AN1x SCENE COMBINATIONS");
    menu.addItem(1, "Scene Control Morph (SCENE 1 + SCENE 2)", snap_.romLoaded,
                 snap_.romLoaded && snap_.ledScene1 && snap_.ledScene2);
    menu.addItem(2, "Store Current Sound -> Scene 1 (STORE + SCENE 1)", snap_.romLoaded);
    menu.addItem(3, "Store Current Sound -> Scene 2 (STORE + SCENE 2)", snap_.romLoaded);
    menu.addItem(4, "Firmware Scene Swap Prompt (STORE + SCENE 1 + 2)", snap_.romLoaded);
    menu.addSeparator();
    menu.addItem(5, "Hold SCENE 1 for Scene Load (enter Voice # + YES)", snap_.romLoaded,
                 scene1Btn_ != nullptr && scene1Btn_->isLatched());
    menu.addItem(6, "Hold SCENE 2 for Scene Load (enter Voice # + YES)", snap_.romLoaded,
                 scene2Btn_ != nullptr && scene2Btn_->isLatched());
    menu.addSeparator();
    menu.addItem(7, "Instant Copy Scene 1 -> Scene 2");
    menu.addItem(8, "Instant Swap Scene 1 <-> Scene 2");

    auto* effTarget = (anchor != nullptr) ? anchor : sceneCtrlBtn_.get();
    juce::Component::SafePointer<An1xPanel> safeThis(this);
    menu.showMenuAsync(makePatchBrowserOptions(effTarget).withTargetComponent(effTarget),
        [safeThis](int res) {
            if (safeThis == nullptr || safeThis->shuttingDown_ || res == 0) return;
            if (res == 1) safeThis->processor_.triggerSceneControlMorph();
            if (res == 2) safeThis->processor_.triggerSceneStorePrompt(1);
            if (res == 3) safeThis->processor_.triggerSceneStorePrompt(2);
            if (res == 4) safeThis->processor_.triggerFirmwareSceneSwapPrompt();
            if (res == 5 && safeThis->scene1Btn_)
                safeThis->scene1Btn_->setLatched(!safeThis->scene1Btn_->isLatched(), true);
            if (res == 6 && safeThis->scene2Btn_)
                safeThis->scene2Btn_->setLatched(!safeThis->scene2Btn_->isLatched(), true);
            if (res == 7) safeThis->processor_.copyScene1To2();
            if (res == 8) safeThis->processor_.swapScenes();
            safeThis->syncFromProcessor();
        });
}

void An1xPanel::openPerfComboMenu(An1xButton* anchor) {
    juce::PopupMenu menu;
    menu.setLookAndFeel(&lookAndFeel_);
    menu.addSectionHeader("AN1x SWITCH COMBINATIONS");
    menu.addItem(1, "Enter Demo Mode (PORTAMENTO + LAYER)", snap_.romLoaded);
    if (anchor != nullptr)
        menu.addItem(2, "Hold Switch Down (Shift-Click Toggle)", true, anchor->isLatched());

    auto* effTarget = (anchor != nullptr) ? static_cast<juce::Component*>(anchor) : static_cast<juce::Component*>(this);
    juce::Component::SafePointer<An1xPanel> safeThis(this);
    juce::Component::SafePointer<An1xButton> safeBtn(anchor);
    menu.showMenuAsync(makePatchBrowserOptions(effTarget).withTargetComponent(effTarget),
        [safeThis, safeBtn](int res) {
            if (safeThis == nullptr || safeThis->shuttingDown_ || res == 0) return;
            if (res == 1) safeThis->processor_.triggerDemoMode();
            if (res == 2 && safeBtn != nullptr)
                safeBtn->setLatched(!safeBtn->isLatched(), true);
            safeThis->syncFromProcessor();
        });
}

void An1xPanel::openPatchBrowser(juce::Component* target, juce::Rectangle<int> localAnchor) {
    const auto names = processor_.getAllVoiceNames();
    const int current = processor_.getCurrentProgram();

    juce::PopupMenu root;
    root.setLookAndFeel(&lookAndFeel_);
    root.addSectionHeader("AN1x - 128 Voices (Live SRAM)");
    for (int bank = 0; bank < 8; ++bank) {
        juce::PopupMenu sub;
        const int start = bank * 16;
        for (int i = 0; i < 16; ++i) {
            const int idx = start + i;
            sub.addItem(idx + 1, names[size_t(idx)], true, idx == current);
        }
        root.addSubMenu(juce::String::formatted("Voices %03d - %03d", start + 1, start + 16), sub);
    }

    auto* effTarget = (target != nullptr) ? target : this;
    juce::Component::SafePointer<An1xPanel> safeThis(this);
    root.showMenuAsync(makePatchBrowserOptions(target, localAnchor).withTargetComponent(effTarget),
        [safeThis](int res) {
            if (safeThis == nullptr || safeThis->shuttingDown_ || res < 1 || res > 128) return;
            safeThis->processor_.setCurrentProgram(res - 1);
            safeThis->syncFromProcessor();
        });
}

// -----------------------------------------------------------------------------
// Top Studio Utility Bar & Live VOP3 Telemetry
// -----------------------------------------------------------------------------

void An1xPanel::drawTopScope(juce::Graphics& g, juce::Rectangle<float> r) const {
    g.setColour(juce::Colour(Palette::kGlassDark));
    g.fillRoundedRectangle(r, 3.5f);
    g.setColour(juce::Colour(0xFF2B3544));
    g.drawRoundedRectangle(r, 3.5f, 0.85f);

    const auto inner = r.reduced(4.0f, 3.0f);
    g.setColour(juce::Colour(Palette::kBandTeal).withAlpha(0.11f));
    g.drawHorizontalLine(int(inner.getCentreY()), inner.getX(), inner.getRight());
    for (int i = 1; i < 4; ++i) {
        g.drawVerticalLine(int(inner.getX() + (float(i) / 4.0f) * inner.getWidth()), inner.getY(), inner.getBottom());
    }

    constexpr int kScopeN = openan1x::AN1xBoard::kScopeSize;
    constexpr int kDrawN = 180;
    int trig = 0;
    for (int i = 1; i < kScopeN - kDrawN - 1; ++i) {
        if (snap_.scope[size_t(i - 1)] <= 0.0f && snap_.scope[size_t(i)] > 0.0f) {
            trig = i;
            break;
        }
    }

    float peak = 0.0f;
    for (int i = 0; i < kDrawN; ++i) {
        peak = std::max(peak, std::fabs(snap_.scope[size_t(trig + i)]));
    }
    const float gain = (peak > 0.04f) ? std::min(1.65f, 0.86f / peak) : 1.0f;

    juce::Path wave;
    const float midY = inner.getCentreY();
    for (int i = 0; i < kDrawN; ++i) {
        const float px = inner.getX() + (float(i) / float(kDrawN - 1)) * inner.getWidth();
        const float s  = std::clamp(snap_.scope[size_t(trig + i)] * gain, -1.0f, 1.0f);
        const float py = midY - s * (inner.getHeight() * 0.44f);
        if (i == 0) {
            wave.startNewSubPath(px, py);
            continue;
        }
        wave.lineTo(px, py);
    }

    const juce::Colour col = (peak > 0.01f) ? juce::Colour(Palette::kLedTeal)
                                            : juce::Colour(Palette::kLedTeal).withAlpha(0.35f);
    if (peak > 0.01f) {
        g.setColour(col.withAlpha(0.24f));
        g.strokePath(wave, juce::PathStrokeType(3.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    g.setColour(col);
    g.strokePath(wave, juce::PathStrokeType(1.25f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void An1xPanel::drawTopVoiceDots(juce::Graphics& g, juce::Rectangle<float> r) const {
    g.setColour(juce::Colour(Palette::kGlassDark));
    g.fillRoundedRectangle(r, 3.5f);
    g.setColour(juce::Colour(0xFF2B3544));
    g.drawRoundedRectangle(r, 3.5f, 0.85f);

    g.setColour(juce::Colour(Palette::kSilkMuted).withAlpha(0.75f));
    g.setFont(fontCondensed(8.2f));
    g.drawText("10 VOICE  |  2x VOP3", int(r.getX()), int(r.getY() + 2.0f), int(r.getWidth()), 10,
               juce::Justification::centred);

    const float startX = r.getX() + 11.0f;
    const float cy = r.getY() + 19.5f;
    for (int v = 0; v < 10; ++v) {
        const float gap = (v >= 5) ? 4.0f : 0.0f;
        const float lx = startX + float(v) * 11.4f + gap;
        const float lvl = snap_.voiceLevels[size_t(v)];
        const juce::Colour col = (v < 5) ? juce::Colour(Palette::kLedTeal) : juce::Colour(Palette::kLedAmber);
        drawRoundLed(g, lx, cy, 2.7f, col, lvl > 0.04f, 0.50f + lvl * 0.50f);
    }
}

void An1xPanel::drawTopStereoMeters(juce::Graphics& g, juce::Rectangle<float> r) const {
    g.setColour(juce::Colour(Palette::kGlassDark));
    g.fillRoundedRectangle(r, 3.5f);
    g.setColour(juce::Colour(0xFF2B3544));
    g.drawRoundedRectangle(r, 3.5f, 0.85f);

    const float peaks[2] = { snap_.peakL, snap_.peakR };
    const char* chLbl[2] = { "L", "R" };
    constexpr int kSegs = 16;
    const auto inner = r.reduced(6.0f, 4.0f);

    for (int ch = 0; ch < 2; ++ch) {
        const float ry = inner.getY() + float(ch) * 10.5f;
        g.setColour(juce::Colour(Palette::kSilkMuted).withAlpha(0.85f));
        g.setFont(fontCondensed(8.5f));
        g.drawText(chLbl[ch], int(inner.getX()), int(ry), 10, 9, juce::Justification::centredLeft);

        const float db = (peaks[ch] > 1e-4f) ? (20.0f * std::log10(peaks[ch])) : -60.0f;
        const float norm = std::clamp((db + 42.0f) / 42.0f, 0.0f, 1.0f);
        const int litCount = int(std::lround(norm * float(kSegs)));

        const float segAreaW = inner.getWidth() - 12.0f;
        const float pitch = segAreaW / float(kSegs);
        for (int s = 0; s < kSegs; ++s) {
            const auto seg = juce::Rectangle<float>(inner.getX() + 12.0f + float(s) * pitch,
                                                    ry + 1.0f, pitch - 1.8f, 6.8f);
            const juce::Colour col = (s >= 14) ? juce::Colour(Palette::kLedRed)
                                   : (s >= 11) ? juce::Colour(Palette::kLedAmber)
                                               : juce::Colour(Palette::kLedGreen);
            g.setColour(s < litCount ? col : col.withAlpha(0.14f));
            g.fillRoundedRectangle(seg, 1.0f);
        }
    }
}

void An1xPanel::drawTopStudioBar(juce::Graphics& g) const {
    juce::ColourGradient barGrad(juce::Colour(Palette::kBarTop), 0.0f, 0.0f,
                                 juce::Colour(Palette::kBarBot), 0.0f, 38.0f, false);
    g.setGradientFill(barGrad);
    g.fillRect(0, 0, kWidth, 38);

    g.setColour(juce::Colours::white.withAlpha(0.07f));
    g.drawHorizontalLine(0, 0.0f, float(kWidth));
    g.setColour(juce::Colours::black.withAlpha(0.80f));
    g.drawHorizontalLine(37, 0.0f, float(kWidth));

    // Product title
    g.setColour(juce::Colour(Palette::kSilkWhite));
    g.setFont(fontSemiCondensed(15.0f));
    g.drawText("OpenAM-AN1x", 16, 8, 106, 22, juce::Justification::centredLeft);

    // Clickable recessed preset & ROM status bar
    g.setColour(juce::Colour(Palette::kGlassDark));
    g.fillRoundedRectangle(presetBarRect_, 4.0f);
    g.setColour(hoverPresetBar_ ? juce::Colour(Palette::kBandTeal).withAlpha(0.75f)
                                : juce::Colour(0xFF2E3848));
    g.drawRoundedRectangle(presetBarRect_, 4.0f, 0.9f);

    drawRoundLed(g, presetBarRect_.getX() + 12.0f, presetBarRect_.getCentreY(), 3.3f,
                 snap_.romLoaded ? juce::Colour(Palette::kLedGreen) : juce::Colour(Palette::kLedAmber),
                 true, 0.95f);

    const juce::String presetLabel = snap_.romLoaded
        ? (juce::String::formatted("%03d  ", snap_.currentVoice + 1) + snap_.currentVoiceName)
        : "NO OS ROM - CLICK LOAD ROM";
    g.setColour(snap_.romLoaded ? juce::Colour(Palette::kSilkWhite) : juce::Colour(Palette::kLedAmber));
    g.setFont(fontSemiCondensed(12.2f));
    g.drawFittedText(presetLabel,
                     presetBarRect_.withTrimmedLeft(22.0f).withTrimmedRight(52.0f).toNearestInt(),
                     juce::Justification::centredLeft, 1);

    // Live VOP3 waveform scope, 10-voice dots, stereo peak meters
    drawTopScope(g, scopeRect_);
    drawTopVoiceDots(g, voicesRect_);
    drawTopStereoMeters(g, meterRect_);

    // Etched divider before zoom pills
    g.setColour(juce::Colours::white.withAlpha(0.12f));
    g.drawVerticalLine(1208, 8.0f, 30.0f);
}

// -----------------------------------------------------------------------------
// Molded Matte-Blue 1997 AN1x Chassis
// -----------------------------------------------------------------------------

void An1xPanel::drawMoldedBlueChassis(juce::Graphics& g) const {
    const auto body = juce::Rectangle<float>(0.0f, 38.0f, float(kWidth), float(kHeight - 38));

    // Signature matte metallic slate-indigo AN1x enclosure
    juce::ColourGradient baseGrad(juce::Colour(Palette::kChassisHi), float(kWidth) * 0.45f, 52.0f,
                                  juce::Colour(Palette::kChassisDeep), float(kWidth) * 0.50f, float(kHeight), false);
    baseGrad.addColour(0.35, juce::Colour(Palette::kChassisMid));
    baseGrad.addColour(0.82, juce::Colour(0xFF203459));
    g.setGradientFill(baseGrad);
    g.fillRect(body);

    // Overlay pre-rendered matte micro-grain texture across chassis
    if (matteGrain_.isValid()) {
        g.setTiledImageFill(matteGrain_, 0, 38, 0.55f);
        g.fillRect(body);
    }

    // Sculpted beveled top rim along upper chassis lip (y = 38..49)
    {
        juce::ColourGradient topRim(juce::Colour(0xFF47689E), 0.0f, 38.0f,
                                    juce::Colour(Palette::kChassisMid), 0.0f, 50.0f, false);
        g.setGradientFill(topRim);
        g.fillRect(0.0f, 38.0f, float(kWidth), 12.0f);
        g.setColour(juce::Colours::white.withAlpha(0.18f));
        g.drawHorizontalLine(39, 14.0f, float(kWidth - 14));
        g.setColour(juce::Colours::black.withAlpha(0.30f));
        g.drawHorizontalLine(50, 20.0f, float(kWidth - 20));
    }

    // Molded dark slate-blue side cheeks (integrated single-shell contour, screwless like real AN1x)
    {
        juce::ColourGradient leftCheek(juce::Colour(Palette::kChassisEdge), 0.0f, 0.0f,
                                       juce::Colour(Palette::kChassisMid), 22.0f, 0.0f, false);
        leftCheek.addColour(0.55, juce::Colour(Palette::kChassisDeep));
        g.setGradientFill(leftCheek);
        g.fillRect(0.0f, 38.0f, 22.0f, float(kHeight - 38));
        g.setColour(juce::Colours::white.withAlpha(0.12f));
        g.drawVerticalLine(16, 46.0f, float(kHeight - 10));

        juce::ColourGradient rightCheek(juce::Colour(Palette::kChassisMid), float(kWidth - 22), 0.0f,
                                        juce::Colour(Palette::kChassisEdge), float(kWidth), 0.0f, false);
        rightCheek.addColour(0.45, juce::Colour(Palette::kChassisDeep));
        g.setGradientFill(rightCheek);
        g.fillRect(float(kWidth - 22), 38.0f, 22.0f, float(kHeight - 38));
        g.setColour(juce::Colours::black.withAlpha(0.30f));
        g.drawVerticalLine(kWidth - 17, 46.0f, float(kHeight - 10));
    }

    // Sculpted horizontal brow seam separating upper panel from keybed & left wheel bay
    {
        const float seamY = 364.0f + float(kDeckShiftY);
        const float ledgeTopY = 354.0f + float(kDeckShiftY);
        const float ledgeBotY = 374.0f + float(kDeckShiftY);
        g.setColour(juce::Colours::black.withAlpha(0.34f));
        g.drawHorizontalLine(int(seamY), 22.0f, 1004.0f);
        g.setColour(juce::Colours::white.withAlpha(0.12f));
        g.drawHorizontalLine(int(seamY) + 1, 22.0f, 1004.0f);

        // Authentic AN1x raised angled chamfer ledge over the upper right keyboard octave
        juce::Path ledge;
        ledge.startNewSubPath(1002.0f, seamY + 2.0f);
        ledge.lineTo(1018.0f, ledgeTopY);
        ledge.lineTo(float(kWidth - 22), ledgeTopY);
        ledge.lineTo(float(kWidth - 22), ledgeBotY);
        ledge.lineTo(1002.0f, ledgeBotY);
        ledge.closeSubPath();

        juce::ColourGradient ledgeGrad(juce::Colour(0xFF3E5E93), 0.0f, ledgeTopY,
                                       juce::Colour(0xFF1A2D4E), 0.0f, ledgeBotY, false);
        g.setGradientFill(ledgeGrad);
        g.fillPath(ledge);
        g.setColour(juce::Colours::white.withAlpha(0.22f));
        g.drawLine(1018.0f, ledgeTopY + 1.0f, float(kWidth - 22), ledgeTopY + 1.0f, 1.1f);
        g.drawLine(1003.0f, seamY + 2.0f, 1018.0f, ledgeTopY + 1.0f, 1.1f);
    }

    // Subtle molded chamfer line dividing bottom-left wheel bay from keybed recess
    g.setColour(juce::Colours::black.withAlpha(0.45f));
    g.drawVerticalLine(188, 368.0f + float(kDeckShiftY), 594.0f + float(kDeckShiftY));
    g.setColour(juce::Colours::white.withAlpha(0.10f));
    g.drawVerticalLine(189, 368.0f + float(kDeckShiftY), 594.0f + float(kDeckShiftY));

    // Recessed black keybed surround framing the 61-key keyboard
    const auto keyWell = juce::Rectangle<float>(190.0f, 370.0f + float(kDeckShiftY), float(kWidth - 212), 222.0f);
    g.setColour(juce::Colour(0xFF06090F));
    g.fillRoundedRectangle(keyWell, 3.0f);
    // Faint dark felt strip directly behind rear key edge
    g.setColour(juce::Colour(0xFF381016));
    g.fillRect(194.0f, 373.0f + float(kDeckShiftY), float(kWidth - 220), 3.0f);

    // Molded matte-blue front chassis rail along bottom edge under keys & wheels
    {
        const float railY = 590.0f + float(kDeckShiftY);
        juce::ColourGradient botRail(juce::Colour(0xFF2D4875), 0.0f, railY,
                                     juce::Colour(0xFF14223C), 0.0f, float(kHeight), false);
        g.setGradientFill(botRail);
        g.fillRect(18.0f, railY, float(kWidth - 36), 20.0f);
        g.setColour(juce::Colours::white.withAlpha(0.16f));
        g.drawHorizontalLine(int(railY) + 1, 22.0f, float(kWidth - 22));
        g.setColour(juce::Colours::black.withAlpha(0.55f));
        g.drawHorizontalLine(kHeight - 1, 0.0f, float(kWidth));
    }
}

// -----------------------------------------------------------------------------
// Zone A: Left Inlay Panel, VOLUME, SCENE, and 8 4-Color Banded Knob Cards
// -----------------------------------------------------------------------------

void An1xPanel::drawKnobCard(juce::Graphics& g, int idx, juce::Rectangle<float> card, int activeGroup) const {
    const auto& leg = kKnobLegends[size_t(idx)];
    const float x = card.getX();
    const float y = card.getY();
    const float w = card.getWidth();
    const float halfW = w * 0.5f;

    // Band geometry matching studio_left.png
    const juce::Rectangle<float> b0L(x,         y,          halfW - 0.5f, 24.0f); // SYNC/FM (led 1)
    const juce::Rectangle<float> b0R(x + halfW + 0.5f, y,   halfW - 0.5f, 24.0f); // PEG/LFO (led 0)
    const juce::Rectangle<float> b1(x,          y + 25.0f,  w,            25.0f); // VCO1 / VCO2 (led 2/3)
    const juce::Rectangle<float> b2(x,          y + 51.0f,  w,            29.0f); // VCF / MIX/VCF (led 5/4)
    const juce::Rectangle<float> b3L(x,         y + 82.0f,  halfW + 1.0f, 20.0f); // VCA (led 6)
    const juce::Rectangle<float> b3R(x + halfW + 2.0f, y + 82.0f, halfW - 2.0f, 22.0f); // Gold join corner
    const juce::Rectangle<float> b4(x,          y + 104.0f, w,            24.0f); // ASSIGN 1..8 (led 7)

    // Subtle dark backing seam behind bands
    g.setColour(juce::Colour(0xFF1A2438));
    g.fillRoundedRectangle(card.expanded(0.5f), 2.5f);

    // Band 0: Authentic dual-tone SYNC/FM (steel-blue left) | PEG/LFO (jet-black right)
    g.setColour(juce::Colour(Palette::kBandSyncBlue));
    g.fillRect(b0L);
    g.setColour(juce::Colour(Palette::kBandDark));
    g.fillRect(b0R);

    // Band 1: Medium steel-blue VCO1 | VCO2
    g.setColour(juce::Colour(Palette::kBandBlue));
    g.fillRect(b1);

    // Band 2: Iconic 1997 seafoam-teal VCF | MIX/VCF
    g.setColour(juce::Colour(Palette::kBandTeal));
    g.fillRect(b2);

    // Band 3 Left: Warm off-white VCA + Band 4 Full: Warm champagne gold-ochre ASSIGN
    g.setColour(juce::Colour(Palette::kBandWhite));
    g.fillRect(b3L);
    g.setColour(juce::Colour(Palette::kBandGold));
    g.fillRect(b3R);
    g.fillRect(b4);

    // Clean outer-edge active-group highlight (avoids harsh vertical lines slicing behind knob)
    auto drawActiveCell = [&](juce::Rectangle<float> r, juce::Colour fillCol, juce::Colour accentCol,
                              bool leftEdge, bool rightEdge, bool bottomEdge) {
        g.setColour(fillCol);
        g.fillRect(r);
        g.setColour(accentCol);
        if (leftEdge)   g.fillRect(r.getX(), r.getY(), 2.4f, r.getHeight());
        if (rightEdge)  g.fillRect(r.getRight() - 2.4f, r.getY(), 2.4f, r.getHeight());
        if (bottomEdge) g.fillRect(r.getX(), r.getBottom() - 2.4f, r.getWidth(), 2.4f);
    };
    if (activeGroup == 1) drawActiveCell(b0L, juce::Colours::white.withAlpha(0.11f), juce::Colours::white.withAlpha(0.92f), true, false, false);
    if (activeGroup == 0) drawActiveCell(b0R, juce::Colours::white.withAlpha(0.12f), juce::Colours::white.withAlpha(0.92f), false, true, false);
    if (activeGroup == 2) drawActiveCell(b1.withWidth(halfW), juce::Colours::white.withAlpha(0.11f), juce::Colours::white.withAlpha(0.92f), true, false, false);
    if (activeGroup == 3) drawActiveCell(b1.withLeft(x + halfW), juce::Colours::white.withAlpha(0.11f), juce::Colours::white.withAlpha(0.92f), false, true, false);
    if (activeGroup == 5) drawActiveCell(b2.withWidth(halfW), juce::Colours::white.withAlpha(0.18f), juce::Colours::white.withAlpha(0.95f), true, false, false);
    if (activeGroup == 4) drawActiveCell(b2.withLeft(x + halfW), juce::Colours::white.withAlpha(0.18f), juce::Colours::white.withAlpha(0.95f), false, true, false);
    if (activeGroup == 6) drawActiveCell(b3L, juce::Colours::white.withAlpha(0.24f), juce::Colour(0xFF102030), true, false, false);
    if (activeGroup == 7) drawActiveCell(b4, juce::Colours::white.withAlpha(0.16f), juce::Colour(0xFF281D08), false, false, true);

    // Subtle dark circular seating shadow right under the knob base so knob grounds cleanly over bands
    const auto kb = knobs_[size_t(idx)].getBounds().toFloat();
    g.setColour(juce::Colours::black.withAlpha(0.26f));
    g.fillEllipse(kb.getCentreX() - 18.5f, kb.getCentreY() - 18.5f, 37.0f, 37.0f);

    // Crisp silkscreen parameter labels in left & right lanes clear of the 42px knob center
    auto drawSideLabel = [&](juce::Rectangle<float> area, const char* text, juce::Colour col,
                             juce::Justification just, float fontSize) {
        g.setColour(col);
        g.setFont(fontCondensed(fontSize));
        g.drawFittedText(text, area.toNearestInt(), just, 2, 0.80f);
    };

    const juce::Colour whiteInk = juce::Colour(Palette::kSilkWhite);
    const juce::Colour darkInk  = juce::Colour(Palette::kSilkDark);

    // Band 0 (above knob — full left & right width)
    drawSideLabel(b0L.reduced(3.0f, 1.0f), leg.syncFm, whiteInk.withAlpha(activeGroup == 1 ? 1.0f : 0.90f),
                  juce::Justification::centredLeft, 8.6f);
    drawSideLabel(b0R.reduced(3.0f, 1.0f), leg.pegLfo, whiteInk.withAlpha(activeGroup == 0 ? 1.0f : 0.90f),
                  juce::Justification::centredRight, 8.6f);

    // Band 1 & Band 2 flank the 42px knob (30px crisp side column on each side!)
    const float flankW = 30.0f;
    drawSideLabel({ x + 3.0f, b1.getY() + 1.0f, flankW, b1.getHeight() - 2.0f },
                  leg.vco1, whiteInk.withAlpha(activeGroup == 2 ? 1.0f : 0.92f),
                  juce::Justification::centredLeft, 8.3f);
    drawSideLabel({ x + w - flankW - 3.0f, b1.getY() + 1.0f, flankW, b1.getHeight() - 2.0f },
                  leg.vco2, whiteInk.withAlpha(activeGroup == 3 ? 1.0f : 0.92f),
                  juce::Justification::centredRight, 8.3f);

    drawSideLabel({ x + 3.0f, b2.getY() + 1.0f, flankW, b2.getHeight() - 2.0f },
                  leg.vcf, darkInk, juce::Justification::centredLeft, 8.3f);
    drawSideLabel({ x + w - flankW - 3.0f, b2.getY() + 1.0f, flankW, b2.getHeight() - 2.0f },
                  leg.mixVcf, darkInk, juce::Justification::centredRight, 8.3f);

    // Band 3 left (VCA white bar)
    drawSideLabel(b3L.reduced(3.5f, 1.0f), leg.vca, darkInk, juce::Justification::centredLeft, 9.0f);

    // Band 4 bottom gold strip: show ASSIGN 1..8 normally, or live AN1x parameter scale while hovering/dragging!
    if (knobs_[size_t(idx)].isMouseOverOrDragging()) {
        const int grp = (activeGroup >= 0 && activeGroup < 8) ? activeGroup : 5;
        const auto valTxt = formatKnobMatrixValue(grp, idx, knobs_[size_t(idx)].getValue());
        g.setColour(juce::Colour(0xFF111824));
        g.fillRoundedRectangle(b4.reduced(10.0f, 3.0f), 2.5f);
        g.setColour(juce::Colour(Palette::kLogoGoldHi));
        g.setFont(fontSemiCondensed(10.6f));
        g.drawFittedText(valTxt, b4.reduced(12.0f, 3.0f).toNearestInt(), juce::Justification::centred, 1);
        return;
    }
    drawSideLabel(b4.reduced(2.0f, 1.0f), leg.assign, darkInk, juce::Justification::centred, 10.2f);
}

void An1xPanel::drawLeftInlayAndKnobs(juce::Graphics& g, int activeGroup) const {
    const auto volBox = juce::Rectangle<float>(38.0f, 72.0f, 74.0f, 128.0f);
    if (masterSlider_.isMouseOverOrDragging()) {
        const int pct = int(std::lround(masterSlider_.getValue() * 100.0));
        g.setColour(juce::Colour(Palette::kLogoGoldHi));
        g.setFont(fontCondensed(9.5f));
        g.drawText(juce::String(pct) + "%", int(volBox.getX()), int(volBox.getY() + 4.0f),
                   int(volBox.getWidth()), 12, juce::Justification::centred);
    }

    // Physical glowing crimson-red round LEDs to the left of Scene 2 (top) & Scene 1 (bottom)
    drawRoundLed(g, 48.0f, 231.0f, 3.8f, juce::Colour(Palette::kLedRed), snap_.ledScene2, 1.0f);
    drawRoundLed(g, 48.0f, 280.0f, 3.8f, juce::Colour(Palette::kLedRed), snap_.ledScene1, 1.0f);

    // All 8 authentic 4-color horizontal banded Knob Cards
    for (int i = 0; i < 8; ++i) {
        drawKnobCard(g, i, knobCardRects_[size_t(i)], activeGroup);
    }
}

// -----------------------------------------------------------------------------
// Zone B: Unified Matte-Black Bezel (Knob Parameter Group + LCD + MDSP FX)
// -----------------------------------------------------------------------------

juce::String An1xPanel::getMdspRightLabel(bool romLoaded, bool fxActive, bool hovered) {
    if (!hovered) return "YSS233 MDSP  |  44.1 kHz";
    if (!romLoaded) return "CLICK TO LOAD ROM";
    return fxActive ? "CLICK TO BYPASS" : "CLICK TO ENABLE";
}

void An1xPanel::drawMdspStrip(juce::Graphics& g, juce::Rectangle<float> strip) const {
    g.setColour(juce::Colour(Palette::kGlassDark));
    g.fillRoundedRectangle(strip, 3.5f);
    g.setColour(hoverMdspStrip_ ? juce::Colour(Palette::kBandTeal).withAlpha(0.75f)
                                : juce::Colour(0xFF263141));
    g.drawRoundedRectangle(strip, 3.5f, 0.9f);

    const auto inner = strip.reduced(9.0f, 5.0f);
    const auto topRow = inner.withHeight(15.0f);
    const auto botRow = inner.withTrimmedTop(16.0f);

    const bool fxLive = snap_.romLoaded && fxActive_;
    drawRoundLed(g, topRow.getX() + 4.0f, topRow.getCentreY(), 2.8f,
                 juce::Colour(Palette::kLedGreen), fxLive, 0.95f);

    const int wetPct = int(std::lround(float(snap_.variWet) * 100.0f / 127.0f));
    const juce::String variText = !snap_.romLoaded
        ? juce::String("YSS233 MDSP STANDBY")
        : (fxActive_
            ? (juce::String(AN1xLcdView::getVariationFxName(snap_.variType)) + "  " + juce::String(wetPct) + "%")
            : juce::String("MDSP BYPASS"));
    g.setColour(fxLive ? juce::Colour(Palette::kLcdCtr) : juce::Colour(Palette::kSilkMuted));
    g.setFont(fontSemiCondensed(10.6f));
    g.drawFittedText(variText, topRow.withTrimmedLeft(13.0f).withTrimmedRight(124.0f).toNearestInt(),
                     juce::Justification::centredLeft, 1);

    g.setColour(juce::Colour(Palette::kSilkMuted).withAlpha(0.76f));
    g.setFont(fontCondensed(8.8f));
    g.drawFittedText(getMdspRightLabel(snap_.romLoaded, fxActive_, hoverMdspStrip_),
                     topRow.withTrimmedLeft(topRow.getWidth() - 122.0f).toNearestInt(),
                     juce::Justification::centredRight, 1);

    // Bottom row: symmetric Delay & Reverb send readouts balanced across full strip width
    constexpr float kColGap = 18.0f;
    const float colW = (botRow.getWidth() - kColGap) * 0.5f;
    auto drawSendMeter = [&](juce::Rectangle<float> col, const char* lbl, uint8_t val) {
        constexpr float kLblW = 24.0f;
        constexpr float kValW = 24.0f;
        constexpr float kPad  = 4.0f;

        g.setColour(juce::Colour(Palette::kSilkMuted).withAlpha(0.84f));
        g.setFont(fontCondensed(8.8f));
        g.drawText(lbl, int(col.getX()), int(col.getY()), int(kLblW), int(col.getHeight()),
                   juce::Justification::centredLeft);

        const float bx = col.getX() + kLblW + 2.0f;
        const float bw = col.getWidth() - kLblW - kValW - kPad - 2.0f;
        const float by = col.getCentreY() - 2.5f;
        g.setColour(juce::Colour(0xFF1A2433));
        g.fillRoundedRectangle(bx, by, bw, 5.0f, 1.5f);
        if (fxLive && val > 0) {
            const float fillW = std::clamp(float(val) / 127.0f, 0.0f, 1.0f) * bw;
            g.setColour(juce::Colour(Palette::kBandTeal).withAlpha(0.88f));
            g.fillRoundedRectangle(bx, by, fillW, 5.0f, 1.5f);
        }

        g.setColour(juce::Colour(Palette::kSilkWhite).withAlpha(fxLive ? 0.88f : 0.45f));
        g.setFont(fontCondensed(9.0f));
        g.drawText(juce::String(int(val)), int(col.getRight() - kValW), int(col.getY()),
                   int(kValW), int(col.getHeight()), juce::Justification::centredRight);
    };
    drawSendMeter(botRow.withWidth(colW), "DLY", snap_.delayLvl);
    drawSendMeter(botRow.withTrimmedLeft(colW + kColGap), "REV", snap_.revLvl);
}

void An1xPanel::drawDisplayBezel(juce::Graphics& g) const {
    // Flush top & bottom with Volume/Scene and 8 Knob Cards (y = 72..334)
    const auto bezel = juce::Rectangle<float>(562.0f, 72.0f, 354.0f, 262.0f);

    // Recessed molded chassis shadow rim around the black acrylic bezel
    g.setColour(juce::Colours::black.withAlpha(0.55f));
    g.fillRoundedRectangle(bezel.expanded(1.5f), 6.0f);
    g.setColour(juce::Colours::white.withAlpha(0.14f));
    g.drawHorizontalLine(int(bezel.getBottom() + 1.5f), bezel.getX() + 4.0f, bezel.getRight() - 4.0f);

    juce::ColourGradient bg(juce::Colour(0xFF141820), bezel.getX(), bezel.getY(),
                            juce::Colour(0xFF0A0D12), bezel.getX(), bezel.getBottom(), false);
    g.setGradientFill(bg);
    g.fillRoundedRectangle(bezel, 5.0f);
    g.setColour(juce::Colour(Palette::kBezelRim));
    g.drawRoundedRectangle(bezel, 5.0f, 1.0f);

    // Crisp white header above the 4x2 Knob Parameter Group tiles
    g.setColour(juce::Colour(Palette::kSilkWhite).withAlpha(0.94f));
    g.setFont(fontCondensed(10.6f));
    g.drawText("KNOB PARAMETER GROUP", 572, 78, 150, 14, juce::Justification::centredLeft);

    // Subtle right header over the LCD window
    g.setColour(juce::Colour(Palette::kSilkMuted).withAlpha(0.62f));
    g.setFont(fontCondensed(9.0f));
    g.drawText("AN1x OS v1.04", 718, 78, 188, 14, juce::Justification::centredRight);
}

// -----------------------------------------------------------------------------
// Zone C: OPENAM Wordmark, Program Change Keypad & 2x2 Performance Legends
// -----------------------------------------------------------------------------

void An1xPanel::drawKeypadAndPerfLegends(juce::Graphics& g) const {
    // Crisp bold wide geometric OPENAM wordmark above Program Change keypad
    {
        g.saveState();
        g.addTransform(juce::AffineTransform::scale(1.12f, 1.0f, 1004.0f, 64.0f));
        g.setColour(juce::Colour(Palette::kSilkWhite));
        g.setFont(fontSemiCondensed(22.5f).withExtraKerningFactor(0.06f));
        g.drawText("OPENAM", 924, 51, 160, 26, juce::Justification::centred);
        g.restoreState();
    }

    // Warm champagne-gold PROGRAM CHANGE sub-header
    g.setColour(juce::Colour(Palette::kLogoGoldHi));
    g.setFont(fontCondensed(10.0f));
    g.drawText("PROGRAM CHANGE", 924, 77, 160, 13, juce::Justification::centred);

    // Keypad top alpha legends & bottom NO / YES/ENTER gold labels
    for (int i = 0; i < 12; ++i) {
        const auto b = keypadBtns_[size_t(i)]->getBounds().toFloat();
        const auto& spec = kKeypadSpecs[size_t(i)];
        if (spec.topLegend[0] != '\0') {
            g.setColour(juce::Colour(Palette::kSilkWhite).withAlpha(0.84f));
            g.setFont(fontCondensed(8.0f));
            g.drawText(juce::String::fromUTF8(spec.topLegend), int(b.getX() - 4.0f), int(b.getY() - 11.5f),
                       int(b.getWidth() + 8.0f), 10, juce::Justification::centred);
        }
        if (spec.botLegend[0] != '\0') {
            g.setColour(juce::Colour(Palette::kLogoGoldHi));
            g.setFont(fontCondensed(8.3f));
            g.drawText(spec.botLegend, int(b.getX() - 6.0f), int(b.getBottom() + 2.5f),
                       int(b.getWidth() + 12.0f), 11, juce::Justification::centred);
        }
    }

    // Subtle etched EDIT rule with generous breathing room below NO / YES/ENTER
    g.setColour(juce::Colour(Palette::kSilkMuted).withAlpha(0.32f));
    g.drawHorizontalLine(257, 926.0f, 984.0f);
    g.drawHorizontalLine(257, 1024.0f, 1082.0f);
    g.setColour(juce::Colour(Palette::kSilkMuted).withAlpha(0.75f));
    g.setFont(fontCondensed(7.8f));
    g.drawText("EDIT", 984, 251, 40, 11, juce::Justification::centred);

    // Performance button silkscreen legends directly beneath each key
    auto drawPerfLbl = [&](const An1xButton& btn, const char* lbl) {
        const auto b = btn.getBounds().toFloat();
        g.setColour(juce::Colour(Palette::kSilkWhite).withAlpha(0.92f));
        g.setFont(fontCondensed(9.2f));
        g.drawText(lbl, int(b.getX() - 4.0f), int(b.getBottom() + 2.0f),
                   int(b.getWidth() + 8.0f), 12, juce::Justification::centred);
    };
    drawPerfLbl(*portaBtn_, "PORTAMENTO");
    drawPerfLbl(*layerBtn_, "LAYER");
    drawPerfLbl(*storeBtn_, "STORE");
    drawPerfLbl(*arpSeqBtn_, "ARPEGGIO/SEQ");
}

// -----------------------------------------------------------------------------
// Zone D: Authentic Vector Champagne-Gold AN1x Emblem & Signal Flow Schematic
// -----------------------------------------------------------------------------

void An1xPanel::drawAn1xGoldEmblem(juce::Graphics& g) const {
    // Left two-line designation matching zoom_logo.png
    g.setColour(juce::Colour(Palette::kLogoGoldHi));
    g.setFont(fontCondensed(9.2f));
    g.drawText("CONTROL SYNTHESIZER", 1084, 67, 112, 12, juce::Justification::centredRight);

    g.setColour(juce::Colour(Palette::kSilkWhite).withAlpha(0.94f));
    g.setFont(fontCondensed(8.2f));
    g.drawText("ANALOG PHYSICAL MODELING", 1084, 79, 112, 11, juce::Justification::centredRight);

    // Custom vector AN1x logo: bold hollow-outlined A & N balanced with solid metallic gold 1 & x
    const float ox = 1201.0f;
    const float oy = 60.0f;
    const float h  = 30.0f;

    juce::ColourGradient goldGrad(juce::Colour(Palette::kLogoGoldHi), ox, oy,
                                  juce::Colour(Palette::kLogoGoldLo), ox, oy + h, false);
    goldGrad.addColour(0.45, juce::Colour(0xFFF4E4BA));

    // Wide slanted geometric 'A'
    juce::Path letterA;
    letterA.startNewSubPath(ox + 0.0f,  oy + h);
    letterA.lineTo(ox + 13.5f, oy);
    letterA.lineTo(ox + 21.5f, oy);
    letterA.lineTo(ox + 33.0f, oy + h);
    letterA.lineTo(ox + 25.8f, oy + h);
    letterA.lineTo(ox + 22.8f, oy + h * 0.77f);
    letterA.lineTo(ox + 9.4f,  oy + h * 0.77f);
    letterA.lineTo(ox + 6.2f,  oy + h);
    letterA.closeSubPath();
    letterA.startNewSubPath(ox + 17.0f, oy + 7.2f);
    letterA.lineTo(ox + 12.2f, oy + h * 0.56f);
    letterA.lineTo(ox + 20.8f, oy + h * 0.56f);
    letterA.closeSubPath();

    // Wide slanted geometric 'N'
    const float nx = ox + 36.5f;
    juce::Path letterN;
    letterN.startNewSubPath(nx + 0.0f,  oy + h);
    letterN.lineTo(nx + 4.8f,  oy);
    letterN.lineTo(nx + 12.2f, oy);
    letterN.lineTo(nx + 24.8f, oy + h - 8.2f);
    letterN.lineTo(nx + 28.4f, oy);
    letterN.lineTo(nx + 34.6f, oy);
    letterN.lineTo(nx + 29.8f, oy + h);
    letterN.lineTo(nx + 22.4f, oy + h);
    letterN.lineTo(nx + 9.8f,  oy + 8.6f);
    letterN.lineTo(nx + 6.0f,  oy + h);
    letterN.closeSubPath();

    // Solid bold slightly slanted '1'
    const float ix = ox + 74.5f;
    juce::Path digit1;
    digit1.startNewSubPath(ix + 0.5f,  oy + 5.2f);
    digit1.lineTo(ix + 7.4f,  oy);
    digit1.lineTo(ix + 12.8f, oy);
    digit1.lineTo(ix + 9.0f,  oy + h);
    digit1.lineTo(ix + 2.8f,  oy + h);
    digit1.lineTo(ix + 6.0f,  oy + 6.6f);
    digit1.lineTo(ix + 0.5f,  oy + 9.2f);
    digit1.closeSubPath();

    // Solid bold lowercase wide slanted 'x'
    const float xx = ox + 89.5f;
    const float xy = oy + 9.5f;
    const float xh = h - 9.5f;
    juce::Path letterX;
    letterX.startNewSubPath(xx + 1.2f,  xy);
    letterX.lineTo(xx + 7.0f,  xy);
    letterX.lineTo(xx + 11.4f, xy + xh * 0.36f);
    letterX.lineTo(xx + 17.8f, xy);
    letterX.lineTo(xx + 23.0f, xy);
    letterX.lineTo(xx + 14.2f, xy + xh * 0.50f);
    letterX.lineTo(xx + 20.6f, xy + xh);
    letterX.lineTo(xx + 14.8f, xy + xh);
    letterX.lineTo(xx + 10.6f, xy + xh * 0.64f);
    letterX.lineTo(xx + 4.0f,  xy + xh);
    letterX.lineTo(xx - 1.0f,  xy + xh);
    letterX.lineTo(xx + 7.6f,  xy + xh * 0.50f);
    letterX.closeSubPath();

    g.setColour(juce::Colours::black.withAlpha(0.45f));
    g.strokePath(letterA, juce::PathStrokeType(2.25f), juce::AffineTransform::translation(0.9f, 1.3f));
    g.strokePath(letterN, juce::PathStrokeType(2.25f), juce::AffineTransform::translation(0.9f, 1.3f));
    g.fillPath(digit1, juce::AffineTransform::translation(0.9f, 1.3f));
    g.fillPath(letterX, juce::AffineTransform::translation(0.9f, 1.3f));

    // Subtle interior gold luster inside hollow A & N so visual weight matches solid 1x
    g.setColour(juce::Colour(Palette::kLogoGoldHi).withAlpha(0.14f));
    g.fillPath(letterA);
    g.fillPath(letterN);

    g.setGradientFill(goldGrad);
    g.strokePath(letterA, juce::PathStrokeType(2.15f, juce::PathStrokeType::mitered, juce::PathStrokeType::butt));
    g.strokePath(letterN, juce::PathStrokeType(2.15f, juce::PathStrokeType::mitered, juce::PathStrokeType::butt));
    g.fillPath(digit1);
    g.fillPath(letterX);
}

void An1xPanel::drawSignalSchematic(juce::Graphics& g, juce::Rectangle<float> r, int activeGroup) const {
    // Interactive AN1x schematic diagram (click stages to jump Knob Parameter Group / toggle FX)
    const bool litCtrl = (activeGroup == 0 || activeGroup == 7);
    const bool litVco  = (activeGroup == 1 || activeGroup == 2 || activeGroup == 3);
    const bool litVcf  = (activeGroup == 4 || activeGroup == 5);
    const bool litVca  = (activeGroup == 6);
    const bool litFx   = (snap_.romLoaded && fxActive_);

    const juce::Colour busFill = juce::Colour(0xFF5D7294);
    const juce::Colour boxFill = juce::Colour(0xFF475C7D);
    const juce::Colour subFill = juce::Colour(0xFF283C5E);
    const juce::Colour litCol  = juce::Colour(Palette::kBandTeal);

    // Top horizontal CTRL modulation bus bar
    const auto ctrlBar = juce::Rectangle<float>(r.getX(), r.getY() + 10.0f, r.getWidth(), 8.0f);
    const bool hovCtrl = (hoverSchematicStage_ == 0);
    g.setColour((litCtrl || hovCtrl) ? litCol.withAlpha(hovCtrl ? 0.90f : 0.72f) : busFill.withAlpha(0.70f));
    g.fillRect(ctrlBar);

    g.setColour(juce::Colour(Palette::kSilkWhite).withAlpha(0.88f));
    g.setFont(fontCondensed(8.2f));
    g.drawText("CTRL", int(r.getX()), int(r.getY()), 34, 10, juce::Justification::centredLeft);

    // 4 main synthesis stage boxes
    const float boxY = r.getY() + 38.0f;
    const float boxH = 66.0f;
    const juce::Rectangle<float> vcoBox(r.getX(),          boxY, 52.0f, boxH);
    const juce::Rectangle<float> vcfBox(r.getX() + 57.0f,  boxY, 55.0f, boxH);
    const juce::Rectangle<float> vcaBox(r.getX() + 117.0f, boxY, 44.0f, boxH);
    const juce::Rectangle<float> fxBox (r.getX() + 166.0f, boxY, 52.0f, boxH);

    // Vertical modulation tap stems from CTRL bus into each stage (behind PEG/LFO2/LFO1 badges)
    g.setColour(busFill.withAlpha(0.72f));
    for (float sx : { vcoBox.getCentreX(), vcfBox.getCentreX(), vcaBox.getCentreX(), fxBox.getCentreX() }) {
        g.drawVerticalLine(int(sx), ctrlBar.getBottom(), boxY);
        g.drawLine(sx - 2.0f, boxY - 2.6f, sx, boxY, 1.0f);
        g.drawLine(sx + 2.0f, boxY - 2.6f, sx, boxY, 1.0f);
    }

    // PEG / LFO2 / LFO1 dark modulation sub-blocks directly below CTRL bus
    const float modY = r.getY() + 21.0f;
    auto drawModTag = [&](float mx, float mw, const char* lbl) {
        g.setColour((litCtrl || hovCtrl) ? juce::Colour(0xFF153835) : juce::Colour(0xFF162033));
        g.fillRoundedRectangle(mx, modY, mw, 11.0f, 1.5f);
        g.setColour((litCtrl || hovCtrl) ? litCol : juce::Colour(Palette::kSilkWhite).withAlpha(0.78f));
        g.setFont(fontCondensed(7.6f));
        g.drawFittedText(lbl, int(mx), int(modY), int(mw), 11, juce::Justification::centred, 1);
    };
    drawModTag(r.getX() + 2.0f,  26.0f, "PEG");
    drawModTag(r.getX() + 34.0f, 28.0f, "LFO2");
    drawModTag(r.getX() + 68.0f, 82.0f, "LFO1");

    auto drawStageBox = [&](juce::Rectangle<float> b, const char* title, bool lit, bool hov) {
        g.setColour(lit ? litCol.withAlpha(hov ? 0.34f : 0.24f)
                        : (hov ? juce::Colours::white.withAlpha(0.14f) : boxFill.withAlpha(0.55f)));
        g.fillRoundedRectangle(b, 2.0f);
        g.setColour(hov ? juce::Colours::white.withAlpha(0.92f)
                        : (lit ? litCol : juce::Colour(Palette::kSilkMuted).withAlpha(0.50f)));
        g.drawRoundedRectangle(b, 2.0f, (lit || hov) ? 1.25f : 0.85f);
        g.setColour((lit || hov) ? juce::Colours::white : juce::Colour(Palette::kSilkWhite).withAlpha(0.88f));
        g.setFont(fontCondensed(8.2f));
        g.drawFittedText(title, int(b.getX()), int(b.getY() + 2.0f), int(b.getWidth()), 10,
                         juce::Justification::centred, 1);
    };

    auto drawSubCell = [&](juce::Rectangle<float> c, const char* txt) {
        g.setColour(subFill);
        g.fillRoundedRectangle(c, 1.5f);
        g.setColour(juce::Colour(Palette::kSilkWhite).withAlpha(0.84f));
        g.setFont(fontCondensed(7.4f));
        g.drawFittedText(txt, c.toNearestInt(), juce::Justification::centred, 1);
    };

    // VCO stage
    drawStageBox(vcoBox, "VCO", litVco, hoverSchematicStage_ == 1);
    drawSubCell({ vcoBox.getX() + 4.0f, vcoBox.getY() + 15.0f, 44.0f, 14.0f }, "VCO1 SYNC");
    drawSubCell({ vcoBox.getX() + 4.0f, vcoBox.getY() + 33.0f, 44.0f, 11.0f }, "FM");
    drawSubCell({ vcoBox.getX() + 4.0f, vcoBox.getY() + 48.0f, 44.0f, 13.0f }, "VCO2");

    // MIX / VCF stage (with authentic AN1x low-pass filter response curve glyph!)
    drawStageBox(vcfBox, "MIX/VCF", litVcf, hoverSchematicStage_ == 2);
    drawSubCell({ vcfBox.getX() + 4.0f,  vcfBox.getY() + 15.0f, 22.0f, 19.0f }, "RING");
    drawSubCell({ vcfBox.getX() + 4.0f,  vcfBox.getY() + 38.0f, 22.0f, 22.0f }, "NOISE");
    {
        const juce::Rectangle<float> fc(vcfBox.getX() + 29.0f, vcfBox.getY() + 15.0f, 22.0f, 24.0f);
        g.setColour(subFill);
        g.fillRoundedRectangle(fc, 1.5f);
        // Classic LPF curve silhouette cleanly clear of the VCF header text
        juce::Path lpf;
        lpf.startNewSubPath(fc.getX() + 3.0f, fc.getBottom() - 3.0f);
        lpf.lineTo(fc.getX() + 3.0f, fc.getY() + 12.5f);
        lpf.lineTo(fc.getX() + 11.0f, fc.getY() + 12.5f);
        lpf.quadraticTo(fc.getX() + 14.0f, fc.getY() + 9.0f, fc.getX() + 15.5f, fc.getY() + 14.0f);
        lpf.lineTo(fc.getRight() - 3.0f, fc.getBottom() - 3.0f);
        lpf.closeSubPath();
        g.setColour(litVcf ? litCol.withAlpha(0.78f) : juce::Colour(Palette::kSilkWhite).withAlpha(0.52f));
        g.fillPath(lpf);
        g.setColour(juce::Colour(Palette::kSilkWhite).withAlpha(0.92f));
        g.setFont(fontCondensed(6.8f));
        g.drawFittedText("VCF", fc.withHeight(9.0f).toNearestInt(), juce::Justification::centred, 1);
    }
    drawSubCell({ vcfBox.getX() + 29.0f, vcfBox.getY() + 43.0f, 22.0f, 17.0f }, "FEG");

    // VCA stage (with triangular amp glyph + feedback node)
    drawStageBox(vcaBox, "VCA", litVca, hoverSchematicStage_ == 3);
    {
        juce::Path ampTri;
        const float tx = vcaBox.getX() + 9.0f;
        const float ty = vcaBox.getY() + 17.0f;
        ampTri.startNewSubPath(tx, ty);
        ampTri.lineTo(tx + 19.0f, ty + 10.0f);
        ampTri.lineTo(tx, ty + 20.0f);
        ampTri.closeSubPath();
        g.setColour(litVca ? litCol.withAlpha(0.85f) : juce::Colour(Palette::kSilkWhite).withAlpha(0.55f));
        g.fillPath(ampTri);
        // Feedback tap node circle beside VCA output
        g.setColour(juce::Colour(Palette::kBandTeal).withAlpha(0.78f));
        g.drawEllipse(vcaBox.getRight() - 10.5f, ty + 6.5f, 7.0f, 7.0f, 1.0f);
    }
    drawSubCell({ vcaBox.getX() + 7.0f, vcaBox.getY() + 43.0f, 30.0f, 17.0f }, "AEG");

    // EFFECT stage
    drawStageBox(fxBox, "EFFECT", litFx, hoverSchematicStage_ == 4);
    drawSubCell({ fxBox.getX() + 4.0f,  fxBox.getY() + 15.0f, 21.0f, 19.0f }, "VARI");
    drawSubCell({ fxBox.getX() + 27.0f, fxBox.getY() + 15.0f, 21.0f, 19.0f }, "EQ");
    drawSubCell({ fxBox.getX() + 4.0f,  fxBox.getY() + 39.0f, 21.0f, 21.0f }, "DLY");
    drawSubCell({ fxBox.getX() + 27.0f, fxBox.getY() + 39.0f, 21.0f, 21.0f }, "REV");

    // Inter-stage signal arrows with tiny directional arrowheads
    const float midY = boxY + 30.0f;
    g.setColour(juce::Colour(Palette::kSilkWhite).withAlpha(0.78f));
    auto drawRightArrow = [&](float x0, float x1, float y) {
        g.drawLine(x0, y, x1, y, 1.15f);
        g.drawLine(x1 - 2.8f, y - 2.2f, x1, y, 1.15f);
        g.drawLine(x1 - 2.8f, y + 2.2f, x1, y, 1.15f);
    };
    drawRightArrow(vcoBox.getRight(), vcfBox.getX(), midY);
    drawRightArrow(vcfBox.getRight(), vcaBox.getX(), midY);
    drawRightArrow(vcaBox.getRight(), fxBox.getX(),  midY);

    // Authentic FEEDBACK loop line with upward return arrowhead from VCA back into MIX/VCF
    const float fbY = boxY + boxH + 7.0f;
    const float fbReturnX = vcfBox.getX() + 14.0f;
    g.setColour(juce::Colour(Palette::kBandTeal).withAlpha(0.76f));
    g.drawLine(vcaBox.getCentreX(), boxY + boxH, vcaBox.getCentreX(), fbY, 1.05f);
    g.drawLine(vcaBox.getCentreX(), fbY, fbReturnX, fbY, 1.05f);
    g.drawLine(fbReturnX, fbY, fbReturnX, boxY + boxH, 1.05f);
    g.drawLine(fbReturnX - 2.2f, boxY + boxH + 2.8f, fbReturnX, boxY + boxH, 1.05f);
    g.drawLine(fbReturnX + 2.2f, boxY + boxH + 2.8f, fbReturnX, boxY + boxH, 1.05f);
    g.setFont(fontCondensed(7.8f));
    g.drawText("FEEDBACK", int(vcfBox.getX() + 18.0f), int(fbY + 1.0f), 84, 10, juce::Justification::centred);
}

void An1xPanel::drawAnalogUnisonModule(juce::Graphics& g) const {
    // Recessed matte-black Analog Unison Ensemble bezel aligned with Display Bezel + Keypad (562..1082)
    const auto box = unisonBoxRect_;
    g.setColour(juce::Colours::black.withAlpha(0.50f));
    g.fillRoundedRectangle(box.expanded(1.2f), 5.0f);
    juce::ColourGradient bg(juce::Colour(0xFF141820), box.getX(), box.getY(),
                            juce::Colour(0xFF0A0D12), box.getX(), box.getBottom(), false);
    g.setGradientFill(bg);
    g.fillRoundedRectangle(box, 4.5f);
    g.setColour(unisonOn_ ? juce::Colour(Palette::kBandTeal).withAlpha(0.70f)
                          : juce::Colour(Palette::kBezelRim));
    g.drawRoundedRectangle(box, 4.5f, 1.0f);

    drawRoundLed(g, box.getX() + 14.0f, box.getCentreY(), 3.2f,
                 juce::Colour(Palette::kLedTeal), unisonOn_, 0.95f);

    g.setColour(juce::Colour(Palette::kLogoGoldHi));
    g.setFont(fontCondensed(9.4f));
    g.drawText("ANALOG", int(box.getX() + 24.0f), int(box.getY() + 7.0f), 68, 12, juce::Justification::centredLeft);
    g.setColour(juce::Colour(Palette::kSilkWhite).withAlpha(0.94f));
    g.setFont(fontSemiCondensed(10.6f));
    g.drawText("UNISON", int(box.getX() + 24.0f), int(box.getY() + 19.0f), 68, 14, juce::Justification::centredLeft);

    auto drawKnobReadout = [&](const juce::Slider& s, const char* title, const juce::String& valTxt, float rx, float rw) {
        const auto kb = s.getBounds().toFloat();
        g.setColour(juce::Colours::black.withAlpha(0.32f));
        g.fillEllipse(kb.reduced(1.5f));
        g.setColour(juce::Colour(Palette::kSilkMuted).withAlpha(0.86f));
        g.setFont(fontCondensed(8.2f));
        g.drawText(title, int(rx), int(box.getY() + 8.0f), int(rw), 11, juce::Justification::centredLeft);
        g.setColour(unisonOn_ ? juce::Colour(Palette::kLedTeal) : juce::Colour(Palette::kSilkWhite).withAlpha(0.88f));
        g.setFont(fontSemiCondensed(10.2f));
        g.drawText(valTxt, int(rx), int(box.getY() + 20.0f), int(rw), 13, juce::Justification::centredLeft);
    };

    const int voicesVal = std::clamp(int(std::lround(unisonVoicesSlider_.getValue())), 2, 12);
    const float detVal = float(unisonDetuneSlider_.getValue());
    const int sprVal = int(std::lround(unisonSpreadSlider_.getValue()));
    drawKnobReadout(unisonVoicesSlider_, "VOICES", juce::String(voicesVal) + "V", 859.0f, 44.0f);
    drawKnobReadout(unisonDetuneSlider_, "DETUNE", juce::String(detVal, 1) + "ct", 943.0f, 50.0f);
    drawKnobReadout(unisonSpreadSlider_, "SPREAD", juce::String(sprVal) + "%", 1031.0f, 46.0f);
}

void An1xPanel::rebuildStaticBackdropIfNeeded(float scale) {
    const float clampedScale = std::clamp(scale, 0.5f, 2.0f);
    const int pw = std::max(1, static_cast<int>(std::lround(static_cast<float>(getWidth()) * clampedScale)));
    const int ph = std::max(1, static_cast<int>(std::lround(static_cast<float>(getHeight()) * clampedScale)));
    if (staticBackdrop_.isValid()
        && staticBackdrop_.getWidth() == pw
        && staticBackdrop_.getHeight() == ph
        && std::abs(staticBackdropScale_ - clampedScale) < 0.01f) {
        return;
    }
    staticBackdropScale_ = clampedScale;
    staticBackdrop_ = juce::Image(juce::Image::RGB, pw, ph, true);
    juce::Graphics bg(staticBackdrop_);
    bg.addTransform(juce::AffineTransform::scale(
        static_cast<float>(pw) / std::max(1.0f, static_cast<float>(getWidth())),
        static_cast<float>(ph) / std::max(1.0f, static_cast<float>(getHeight()))));
    drawMoldedBlueChassis(bg);
    // Static left slate-blue L-inlay + VOLUME/SCENE boxes MUST paint behind drawDisplayBezel (x=28..616 vs bezel x=562)
    const auto inlay = juce::Rectangle<float>(28.0f, 62.0f, 588.0f, 282.0f);
    bg.setColour(juce::Colour(Palette::kInlayBg));
    bg.fillRoundedRectangle(inlay, 3.0f);
    bg.setColour(juce::Colour(Palette::kInlayBorder));
    bg.drawRoundedRectangle(inlay, 3.0f, 1.0f);

    const auto volBox = juce::Rectangle<float>(38.0f, 72.0f, 74.0f, 128.0f);
    bg.setColour(juce::Colour(Palette::kBezelBlack));
    bg.fillRoundedRectangle(volBox, 3.0f);
    bg.setColour(juce::Colour(Palette::kBezelRim));
    bg.drawRoundedRectangle(volBox, 3.0f, 0.9f);
    bg.setColour(juce::Colour(Palette::kSilkWhite).withAlpha(0.92f));
    bg.setFont(fontCondensed(10.5f));
    bg.drawText("VOLUME", int(volBox.getX()), int(volBox.getBottom() - 24.0f), int(volBox.getWidth()), 14,
                juce::Justification::centred);

    const auto sceneBox = juce::Rectangle<float>(38.0f, 206.0f, 74.0f, 128.0f);
    bg.setColour(juce::Colour(Palette::kSceneBg));
    bg.fillRoundedRectangle(sceneBox, 3.0f);
    bg.setColour(juce::Colour(0xFF1A2A47));
    bg.drawRoundedRectangle(sceneBox, 3.0f, 0.9f);
    bg.setColour(juce::Colour(Palette::kSilkWhite).withAlpha(0.58f));
    bg.drawLine(94.0f, 231.0f, 106.0f, 231.0f, 1.0f);
    bg.drawLine(106.0f, 231.0f, 106.0f, 255.0f, 1.0f);
    bg.drawLine(106.0f, 255.0f, 102.0f, 255.0f, 1.0f);
    bg.drawLine(106.0f, 255.0f, 106.0f, 280.0f, 1.0f);
    bg.drawLine(94.0f, 280.0f, 106.0f, 280.0f, 1.0f);
    bg.setColour(juce::Colour(Palette::kSilkWhite).withAlpha(0.92f));
    bg.setFont(fontCondensed(10.5f));
    bg.drawText("SCENE", int(sceneBox.getX()), int(sceneBox.getBottom() - 22.0f), int(sceneBox.getWidth()), 14,
                juce::Justification::centred);

    drawDisplayBezel(bg);
    drawKeypadAndPerfLegends(bg);
    drawAn1xGoldEmblem(bg);
}

void An1xPanel::paint(juce::Graphics& g) {
    const int activeGroup = getActiveKnobGroupIndex();
    const float physScale = std::max(1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    rebuildStaticBackdropIfNeeded(physScale);
    g.setImageResamplingQuality(juce::Graphics::lowResamplingQuality);
    g.drawImage(staticBackdrop_, getLocalBounds().toFloat(), juce::RectanglePlacement::stretchToFit);

    drawTopStudioBar(g);
    drawLeftInlayAndKnobs(g, activeGroup);
    drawMdspStrip(g, mdspStripRect_);
    drawSignalSchematic(g, schematicRect_, activeGroup);
    drawAnalogUnisonModule(g);
    drawParamGrid(g);
}

void An1xPanel::drawParamGrid(juce::Graphics& g) const {
    const auto& row = kParamGrid[size_t(std::clamp(snap_.editRotaryPos, 0, 5))];
    for (size_t i = 0; i < row.size(); ++i) {
        const auto b = paramUpBtns_[i]->getBounds();
        g.setColour(juce::Colour(Palette::kBandTeal));
        g.setFont(fontCondensed(7.8f));
        g.drawText(row[i].group, b.getX() - 6, 336, 100, 9, juce::Justification::centredLeft);
        g.setColour(juce::Colour(Palette::kSilkWhite));
        g.setFont(fontCondensed(8.6f));
        g.drawText(row[i].name, b.getCentreX() - 25, 345, 50, 10, juce::Justification::centred);
    }
    juce::Path marks;
    marks.addTriangle(31.0f, 368.0f, 39.0f, 368.0f, 35.0f, 360.0f);
    marks.addTriangle(31.0f, 378.0f, 39.0f, 378.0f, 35.0f, 386.0f);
    g.setColour(juce::Colour(Palette::kSilkWhite).withAlpha(0.85f));
    g.fillPath(marks);
}

void An1xPanel::setScrollWheelEnabled(bool enabled) {
    masterSlider_.setScrollWheelEnabled(enabled);
    for (auto& k : knobs_) k.setScrollWheelEnabled(enabled);
    unisonVoicesSlider_.setScrollWheelEnabled(enabled);
    unisonDetuneSlider_.setScrollWheelEnabled(enabled);
    unisonSpreadSlider_.setScrollWheelEnabled(enabled);
    editRotary_.setScrollWheelEnabled(enabled);
    modWheel_.setScrollWheelEnabled(enabled);
}

juce::String An1xPanel::knobMatrixParamTitle(int groupLedIdx, int knobIdx) {
    static constexpr const char* kGroupNames[8] = {
        "PEG/LFO", "SYNC/FM", "VCO1", "VCO2", "MIX/VCF", "VCF", "VCA", "ASSIGN"
    };
    static constexpr const char* kParamNames[8][8] = {
        { "PEG Decay", "PEG Depth", "PEG Sw", "Port Time", "LFO1 Wave", "LFO1 Spd", "LFO1 Dly", "LFO2 Spd" },
        { "Algorithm", "Sync Pitch", "Sync Pitch Depth", "Sync Pitch Src", "Sync Pmod Sw", "FM Depth", "FM Src1", "FM Src2" },
        { "Wave", "Pitch", "Fine", "Edge", "PW", "PWM Depth", "PWM Src", "Pmod Depth" },
        { "Wave", "Pitch", "Fine", "Edge", "PW", "PWM Depth", "PWM Src", "Pmod Depth" },
        { "VCO1 Level", "VCO2 Level", "Ring Mod", "Noise Level", "HPF", "VCF Type", "Fmod Depth", "Key Track" },
        { "FEG Attack", "FEG Decay", "FEG Sustain", "FEG Release", "VCF Cutoff", "Resonance", "FEG Depth", "FEG Vel Sens" },
        { "AEG Attack", "AEG Decay", "AEG Sustain", "AEG Release", "Feedback", "Volume", "Amod Depth", "AEG Vel Sens" },
        { "ASSIGN 1", "ASSIGN 2", "ASSIGN 3", "ASSIGN 4", "ASSIGN 5", "ASSIGN 6", "ASSIGN 7", "ASSIGN 8" }
    };
    const int g = std::clamp(groupLedIdx, 0, 7);
    const int k = std::clamp(knobIdx, 0, 7);
    if (g == 7) return kParamNames[7][k];
    return juce::String(kGroupNames[g]) + ": " + kParamNames[g][k];
}

juce::String An1xPanel::formatKnobMatrixValue(int groupLedIdx, int knobIdx, double norm0to1) {
    const double n = std::clamp(norm0to1, 0.0, 1.0);
    const int v127 = std::clamp(int(std::lround(n * 127.0)), 0, 127);
    const int g = std::clamp(groupLedIdx, 0, 7);
    const int k = std::clamp(knobIdx, 0, 7);

    auto fmtSigned = [](int v, const char* unit = "") {
        if (v > 0) return "+" + juce::String(v) + unit;
        return juce::String(v) + unit;
    };
    auto pickChoice = [v127](const char* const* items, int count) -> juce::String {
        const int idx = std::clamp((v127 * count) / 128, 0, count - 1);
        return items[idx];
    };

    static constexpr const char* kLfo1Waves[21] = {
        "sine", "sine+", "sine++", "sin180+", "sin180++",
        "tri", "tri+", "tri++", "tri180+", "tri180++",
        "squ", "squ++", "squ180++",
        "saw dwn", "saw dwn++", "saw up", "saw up++",
        "s/h", "s/h++", "s/h2", "s/h2++"
    };
    static constexpr const char* kPegSw[3]      = { "VCO1", "VCO2", "both" };
    static constexpr const char* kAlgs[4]       = { "ONLY", "BOTH", "VCO1", "VCO2" };
    static constexpr const char* kModSrc[5]     = { "Fixed", "PEG", "FEG", "LFO1", "LFO2" };
    static constexpr const char* kPwmSrc[5]     = { "PW", "PEG", "FEG", "LFO1", "LFO2" };
    static constexpr const char* kSyncPmodSw[3] = { "mastr", "slave", "both" };
    static constexpr const char* kVcoWaves[4]   = { "Saw", "Pulse", "Saw2", "Mix" };
    static constexpr const char* kVcfTypes[6]   = { "LPF24", "LPF18", "LPF12", "BPF", "HPF12", "BEF" };

    if (g == 0) { // PEG/LFO
        if (k == 0) return fmtSigned(v127 - 64);
        if (k == 1) return fmtSigned(v127 - 64, " st");
        if (k == 2) return pickChoice(kPegSw, 3);
        if (k == 4) return pickChoice(kLfo1Waves, 21);
        return juce::String(v127);
    }
    if (g == 1) { // SYNC/FM
        if (k == 0) return pickChoice(kAlgs, 4);
        if (k == 1 || k == 2 || k == 5) return fmtSigned(v127 - 64);
        if (k == 3 || k == 6 || k == 7) return pickChoice(kModSrc, 5);
        return pickChoice(kSyncPmodSw, 3);
    }
    if (g == 2 || g == 3) { // VCO1 / VCO2
        if (k == 0) return pickChoice(kVcoWaves, 4);
        if (k == 1) return fmtSigned(v127 - 64, " st");
        if (k == 2) return fmtSigned(std::clamp(int(std::lround((n - 0.5) * 100.0)), -50, 50), " ct");
        if (k == 5) return fmtSigned(v127 - 64);
        if (k == 6) return pickChoice(kPwmSrc, 5);
        return juce::String(v127);
    }
    if (g == 4) { // MIX/VCF
        if (k == 5) return pickChoice(kVcfTypes, 6);
        if (k == 6) return fmtSigned(v127 - 64);
        if (k == 7) return fmtSigned(std::clamp(int(std::lround(-32.0 + n * 95.0)), -32, 63));
        return juce::String(v127);
    }
    if (g == 5 || g == 6) { // VCF / VCA
        if (k == 6 || k == 7) return fmtSigned(v127 - 64);
        return juce::String(v127);
    }
    return juce::String(v127); // ASSIGN 1..8
}

void An1xPanel::notifySliderHover(juce::Component* comp, bool entered) {
    if (!onHoverInfo) return;
    if (!entered) {
        onHoverInfo({}, {}, -1, false, false, {});
        return;
    }
    if (comp == &masterSlider_) {
        const juce::String id("master_volume");
        onHoverInfo("Master Volume", juce::String(juce::roundToInt(masterSlider_.getValue() * 100.0)) + "%",
                    processor_.midiCc().assignment(id), processor_.midiCc().isLocked(id),
                    processor_.midiCc().isLearning(id),
                    "Master output level (double-click reset, right-click for Lock/CC)");
        return;
    }
    for (int i = 0; i < 8; ++i) {
        if (comp == &knobs_[static_cast<size_t>(i)]) {
            const juce::String id = "knob_" + juce::String(i + 1);
            const int activeGrp = getActiveKnobGroupIndex();
            const int grp = (activeGrp >= 0 && activeGrp < 8) ? activeGrp : 5;
            onHoverInfo(knobMatrixParamTitle(grp, i),
                        formatKnobMatrixValue(grp, i, knobs_[static_cast<size_t>(i)].getValue()),
                        processor_.midiCc().assignment(id), processor_.midiCc().isLocked(id),
                        processor_.midiCc().isLearning(id),
                        "AN1x Control Knob " + juce::String(i + 1)
                            + " (Shift/Cmd-click previews on LCD, double-click center, right-click Lock/CC)");
            return;
        }
    }
    if (comp == &unisonVoicesSlider_) {
        const juce::String id("openam_unison_voices");
        onHoverInfo("Unison Voices", juce::String(juce::roundToInt(unisonVoicesSlider_.getValue())) + " Voices",
                    processor_.midiCc().assignment(id), processor_.midiCc().isLocked(id),
                    processor_.midiCc().isLearning(id),
                    "Stacked Analog Unison voice cards (2..12, right-click for Lock/CC)");
        return;
    }
    if (comp == &unisonDetuneSlider_) {
        const juce::String id("openam_unison_detune");
        onHoverInfo("Unison Detune", juce::String(unisonDetuneSlider_.getValue(), 1) + " ct",
                    processor_.midiCc().assignment(id), processor_.midiCc().isLocked(id),
                    processor_.midiCc().isLearning(id),
                    "Analog Unison pitch spread in cents (0..50 ct, right-click for Lock/CC)");
        return;
    }
    if (comp == &unisonSpreadSlider_) {
        const juce::String id("openam_unison_spread");
        onHoverInfo("Unison Spread", juce::String(juce::roundToInt(unisonSpreadSlider_.getValue())) + "%",
                    processor_.midiCc().assignment(id), processor_.midiCc().isLocked(id),
                    processor_.midiCc().isLearning(id),
                    "Equal-power stereo width with ZDF low-band center anchor (right-click for Lock/CC)");
    }
}

void An1xPanel::openSliderContextMenu(juce::Component* comp) {
    if (comp == &masterSlider_) {
        processor_.midiCc().showMenu("master_volume", masterSlider_);
        return;
    }
    for (int i = 0; i < 8; ++i) {
        if (comp == &knobs_[static_cast<size_t>(i)]) {
            processor_.midiCc().showMenu("knob_" + juce::String(i + 1), knobs_[static_cast<size_t>(i)]);
            return;
        }
    }
    if (comp == &unisonVoicesSlider_) { processor_.midiCc().showMenu("openam_unison_voices", unisonVoicesSlider_); return; }
    if (comp == &unisonDetuneSlider_) { processor_.midiCc().showMenu("openam_unison_detune", unisonDetuneSlider_); return; }
    if (comp == &unisonSpreadSlider_) { processor_.midiCc().showMenu("openam_unison_spread", unisonSpreadSlider_); }
}

} // namespace an1xui

namespace {

// Phase 3 Interactive AN1x Deep Editor Overlay:
// 4-Track Free EG curve canvas, 16-Slot Control Matrix, 16-Step Sequencer pitch grid,
// Scene 1->2 Copy / Scene 1<->2 Swap, Expanded 30-Voice Polyphony, and AN Link HW MIDI Out.
class An1xDeepEditorOverlay final : public juce::Component {
public:
    An1xDeepEditorOverlay(OpenAN1xProcessor& proc, std::function<void()> onClose)
        : proc_(proc), onClose_(std::move(onClose)) {
        setTitle("AN1x Visual Editor");
        closeBtn_.setButtonText("Close");
        closeBtn_.setTooltip("Close the AN1x Visual Editor (Esc)");
        closeBtn_.onClick = [this]() { setVisible(false); if (onClose_) onClose_(); };
        addAndMakeVisible(closeBtn_);

        copySceneBtn_.setButtonText("Copy Scene 1 -> 2");
        copySceneBtn_.setTooltip("Copy Scene 1 parameters into Scene 2 in the live edit buffer");
        copySceneBtn_.onClick = [this]() { proc_.copyScene1To2(); repaint(); };
        addAndMakeVisible(copySceneBtn_);

        swapSceneBtn_.setButtonText("Swap Scene 1 <-> 2");
        swapSceneBtn_.setTooltip("Exchange Scene 1 and Scene 2 parameters in the live edit buffer");
        swapSceneBtn_.onClick = [this]() { proc_.swapScenes(); repaint(); };
        addAndMakeVisible(swapSceneBtn_);

        expPolyBtn_.setButtonText("30-Voice Expanded Poly");
        expPolyBtn_.setTooltip("Run three synchronized dual-VOP3 boards for 30-voice polyphony (idle boards sleep)");
        expPolyBtn_.setToggleState(proc_.isExpandedPolyphony(), juce::dontSendNotification);
        expPolyBtn_.onClick = [this]() { proc_.setExpandedPolyphony(expPolyBtn_.getToggleState()); };
        addAndMakeVisible(expPolyBtn_);

        midiLinkBox_.setTooltip("Mirror program and knob edits to an external hardware MIDI output");
        midiLinkBox_.addItem("AN Link: Off", 1);
        midiOutDevices_ = juce::MidiOutput::getAvailableDevices();
        for (int i = 0; i < midiOutDevices_.size(); ++i)
            midiLinkBox_.addItem("AN Link: " + midiOutDevices_[i].name, i + 2);
        midiLinkBox_.setSelectedId(1, juce::dontSendNotification);
        midiLinkBox_.onChange = [this]() {
            const int idx = midiLinkBox_.getSelectedId() - 2;
            if (idx >= 0 && idx < midiOutDevices_.size())
                proc_.setHardwareMidiLink(midiOutDevices_[idx].identifier);
            else
                proc_.setHardwareMidiLink({});
        };
        addAndMakeVisible(midiLinkBox_);

        for (int t = 0; t < 4; ++t) {
            trackBtns_[static_cast<size_t>(t)].setButtonText("FEG Track " + juce::String(t + 1));
            trackBtns_[static_cast<size_t>(t)].setTooltip("Select Free EG Track " + juce::String(t + 1) + " for curve drawing");
            trackBtns_[static_cast<size_t>(t)].onClick = [this, t]() { activeTrack_ = t; repaint(); };
            addAndMakeVisible(trackBtns_[static_cast<size_t>(t)]);
        }
    }

    void paint(juce::Graphics& g) override {
        const auto b = getLocalBounds().toFloat();
        g.fillAll(juce::Colour(0xF4121926u));
        g.setColour(juce::Colour(0xFF39C5BBu));
        g.drawRoundedRectangle(b.reduced(1.5f), 6.0f, 1.5f);

        g.setColour(juce::Colours::white);
        g.setFont(juce::FontOptions(14.5f, juce::Font::bold));
        g.drawText("OPENAM AN1x - FREE EG / CONTROL MATRIX / 16-STEP SEQ / AN LINK",
                   14, 10, 560, 24, juce::Justification::centredLeft);

        // 1. 4-Track Free EG Interactive Curve Canvas (drag to draw straight into AN1x SRAM!)
        g.setColour(juce::Colour(0xFF0B111Au));
        g.fillRoundedRectangle(fegRect_, 5.0f);
        g.setColour(juce::Colour(0xFF28425Cu));
        g.drawRoundedRectangle(fegRect_, 5.0f, 1.0f);
        g.setColour(juce::Colour(0xFF8AA8C4u));
        g.setFont(juce::FontOptions(11.0f));
        g.drawText("4-TRACK FREE EG (Drag curve - Track " + juce::String(activeTrack_ + 1) + ")",
                   fegRect_.reduced(8.0f, 4.0f), juce::Justification::topLeft);

        static constexpr uint32_t kTrackCols[4] = { 0xFF39C5BBu, 0xFFF2B441u, 0xFFE6534Bu, 0xFF63A8FFu };
        // AN1x Edit Buffer: Voice Common = +0x0000..+0x0067 (104 B), Free EG = +0x0068..+0x0367 (4 x 192 B).
        constexpr size_t kFegBase = 0x0068u;
        constexpr size_t kFegTrackStride = 192u;
        for (int t = 0; t < 4; ++t) {
            juce::Path path;
            for (int pt = 0; pt < 32; ++pt) {
                const uint8_t raw = proc_.readEditBufferByte(kFegBase + static_cast<size_t>(t) * kFegTrackStride + static_cast<size_t>(pt * 6));
                const float x = fegRect_.getX() + 10.0f + (fegRect_.getWidth() - 20.0f) * (float(pt) / 31.0f);
                const float y = fegRect_.getBottom() - 10.0f - (fegRect_.getHeight() - 32.0f) * (float(raw) / 255.0f);
                if (pt == 0) path.startNewSubPath(x, y);
                else path.lineTo(x, y);
            }
            g.setColour(juce::Colour(kTrackCols[t]).withAlpha(t == activeTrack_ ? 0.95f : 0.35f));
            g.strokePath(path, juce::PathStrokeType(t == activeTrack_ ? 2.4f : 1.2f));
        }

        // 2. 16-Step Sequencer Interactive Pitch Bar Grid
        g.setColour(juce::Colour(0xFF0B111Au));
        g.fillRoundedRectangle(seqRect_, 5.0f);
        g.setColour(juce::Colour(0xFF28425Cu));
        g.drawRoundedRectangle(seqRect_, 5.0f, 1.0f);
        g.setColour(juce::Colour(0xFF8AA8C4u));
        g.drawText("16-STEP SEQUENCER (Click/Drag bars to edit pitch)", seqRect_.reduced(8.0f, 4.0f), juce::Justification::topLeft);

        const size_t seqBase = openan1x::AN1xBoard::kStepSeqOffset - openan1x::AN1xBoard::kEditBufOffset;
        const float colW = (seqRect_.getWidth() - 20.0f) / 16.0f;
        for (int i = 0; i < 16; ++i) {
            const uint8_t raw = proc_.readEditBufferByte(seqBase + static_cast<size_t>(i)) & 0x7Fu;
            const float norm = std::clamp(float(raw) / 127.0f, 0.05f, 1.0f);
            const float bx = seqRect_.getX() + 10.0f + float(i) * colW + 2.0f;
            const float maxH = seqRect_.getHeight() - 36.0f;
            const float bh = maxH * norm;
            g.setColour(juce::Colour(0xFF39C5BBu).withAlpha(0.85f));
            g.fillRoundedRectangle(bx, seqRect_.getBottom() - 14.0f - bh, colW - 4.0f, bh, 2.5f);
            g.setColour(juce::Colour(0xFF9EB4CAu));
            g.setFont(juce::FontOptions(9.5f));
            g.drawText(juce::String(i + 1), int(bx), int(seqRect_.getBottom() - 13.0f), int(colW - 4.0f), 12, juce::Justification::centred);
        }

        // 3. 16-Slot Control Matrix live view
        g.setColour(juce::Colour(0xFF0B111Au));
        g.fillRoundedRectangle(matRect_, 5.0f);
        g.setColour(juce::Colour(0xFF28425Cu));
        g.drawRoundedRectangle(matRect_, 5.0f, 1.0f);
        g.setColour(juce::Colour(0xFF8AA8C4u));
        g.setFont(juce::FontOptions(11.0f));
        g.drawText("16-SLOT CONTROL MATRIX (SRAM Live View)", matRect_.reduced(8.0f, 4.0f), juce::Justification::topLeft);

        const auto snap = proc_.getUiSnapshot();
        const size_t sceneOff = (snap.ledScene2 && !snap.ledScene1)
            ? openan1x::AN1xBoard::kScene2Offset
            : openan1x::AN1xBoard::kScene1Offset;
        // Each AN1x Scene (0x74 bytes) stores its 16-slot Control Matrix at +0x44..+0x73 (16 x 3 bytes).
        const size_t matBase = (sceneOff - openan1x::AN1xBoard::kEditBufOffset) + 0x0044u;
        const float rowH = (matRect_.getHeight() - 28.0f) / 8.0f;
        const float halfW = (matRect_.getWidth() - 20.0f) * 0.5f;
        g.setFont(juce::FontOptions(10.0f));
        for (int s = 0; s < 16; ++s) {
            const int col = s / 8;
            const int row = s % 8;
            const uint8_t src = proc_.readEditBufferByte(matBase + static_cast<size_t>(s * 3)) & 0x7Fu;
            const uint8_t dst = proc_.readEditBufferByte(matBase + static_cast<size_t>(s * 3 + 1)) & 0x7Fu;
            const int dep = static_cast<int>(proc_.readEditBufferByte(matBase + static_cast<size_t>(s * 3 + 2)) & 0x7Fu) - 64;
            const float rx = matRect_.getX() + 10.0f + float(col) * halfW;
            const float ry = matRect_.getY() + 24.0f + float(row) * rowH;
            g.setColour(juce::Colour(0xFFD8E4F0u));
            g.drawText(juce::String::formatted("M%02d  Src:%02u -> Dst:%02u  (%+d)", s + 1, src, dst, dep),
                       int(rx), int(ry), int(halfW - 6.0f), int(rowH), juce::Justification::centredLeft);
        }
    }

    void resized() override {
        auto r = getLocalBounds().reduced(12);
        auto top = r.removeFromTop(28);
        closeBtn_.setBounds(top.removeFromRight(68));
        top.removeFromRight(8);
        midiLinkBox_.setBounds(top.removeFromRight(175));
        top.removeFromRight(8);
        expPolyBtn_.setBounds(top.removeFromRight(160));
        r.removeFromTop(8);

        auto act = r.removeFromTop(26);
        for (int t = 0; t < 4; ++t) {
            trackBtns_[static_cast<size_t>(t)].setBounds(act.removeFromLeft(94));
            act.removeFromLeft(4);
        }
        swapSceneBtn_.setBounds(act.removeFromRight(142));
        act.removeFromRight(6);
        copySceneBtn_.setBounds(act.removeFromRight(138));
        r.removeFromTop(8);

        auto upper = r.removeFromTop(r.getHeight() * 48 / 100);
        fegRect_ = upper.toFloat();
        r.removeFromTop(8);
        seqRect_ = r.removeFromLeft(r.getWidth() * 52 / 100).toFloat();
        r.removeFromLeft(8);
        matRect_ = r.toFloat();
    }

    void mouseDown(const juce::MouseEvent& e) override {
        if (e.mods.isPopupMenu() || e.mods.isAltDown() || e.mods.isMiddleButtonDown()) return;
        editAt(e.position);
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        if (e.mods.isPopupMenu() || e.mods.isAltDown() || e.mods.isMiddleButtonDown()) return;
        editAt(e.position);
    }

private:
    void editAt(juce::Point<float> p) {
        if (fegRect_.contains(p)) {
            const float fx = std::clamp((p.x - (fegRect_.getX() + 10.0f)) / std::max(1.0f, fegRect_.getWidth() - 20.0f), 0.0f, 1.0f);
            const float fy = std::clamp((fegRect_.getBottom() - 10.0f - p.y) / std::max(1.0f, fegRect_.getHeight() - 32.0f), 0.0f, 1.0f);
            const int pt = std::clamp(juce::roundToInt(fx * 31.0f), 0, 31);
            const uint8_t val = static_cast<uint8_t>(std::clamp(juce::roundToInt(fy * 255.0f), 0, 255));
            const size_t base = 0x0068u + static_cast<size_t>(activeTrack_) * 192u + static_cast<size_t>(pt * 6);
            for (size_t k = 0; k < 6; ++k)
                proc_.writeEditBufferByte(base + k, val);
            repaint();
            return;
        }
        if (seqRect_.contains(p)) {
            const float fx = std::clamp((p.x - (seqRect_.getX() + 10.0f)) / std::max(1.0f, seqRect_.getWidth() - 20.0f), 0.0f, 0.999f);
            const float fy = std::clamp((seqRect_.getBottom() - 14.0f - p.y) / std::max(1.0f, seqRect_.getHeight() - 36.0f), 0.0f, 1.0f);
            const int step = std::clamp(static_cast<int>(fx * 16.0f), 0, 15);
            const uint8_t note = static_cast<uint8_t>(std::clamp(juce::roundToInt(fy * 96.0f + 24.0f), 24, 108));
            const size_t seqBase = openan1x::AN1xBoard::kStepSeqOffset - openan1x::AN1xBoard::kEditBufOffset;
            proc_.writeEditBufferByte(seqBase + static_cast<size_t>(step), note);
            repaint();
        }
    }

    OpenAN1xProcessor& proc_;
    std::function<void()> onClose_;
    suite::MenuGuard<juce::TextButton> closeBtn_, copySceneBtn_, swapSceneBtn_;
    suite::MenuGuard<juce::ToggleButton> expPolyBtn_;
    juce::ComboBox midiLinkBox_;
    juce::Array<juce::MidiDeviceInfo> midiOutDevices_;
    std::array<suite::MenuGuard<juce::TextButton>, 4> trackBtns_;
    int activeTrack_ = 0;
    juce::Rectangle<float> fegRect_, seqRect_, matRect_;
};

} // namespace

// -----------------------------------------------------------------------------
// OpenAN1xEditor (Aspect-Ratio-Locked Resizable VST3 / AU / CLAP / Standalone)
// -----------------------------------------------------------------------------

OpenAN1xEditor::OpenAN1xEditor(OpenAN1xProcessor& proc)
    : AudioProcessorEditor(&proc),
      processor_(proc),
      panel_(proc) {
    setTitle("OpenAM-AN1x");
    setDescription("Hardware-Level AN1x Virtual Analog Synthesizer Emulator");

    addAndMakeVisible(panel_);
    addAndMakeVisible(hoverBar_);

    suite::SuiteToolbar::Callbacks tb;
    tb.onOpenBrowser = [this]() { togglePatchBrowserOverlay(); };
    tb.onPrevPatch = [this]() {
        const int cur = processor_.getCurrentProgram();
        processor_.setCurrentProgram((cur + 127) % 128);
    };
    tb.onNextPatch = [this]() {
        const int cur = processor_.getCurrentProgram();
        processor_.setCurrentProgram((cur + 1) % 128);
    };
    tb.onUndo = [this]() { processor_.performUndo(); };
    tb.onRedo = [this]() { processor_.performRedo(); };
    tb.onSelectAb = [this](int slot) { processor_.selectAbSlot(slot); };
    tb.onCopyAb = [this]() { processor_.copyActiveAbSlot(); };
    tb.onPanic = [this]() {
        stopAuditionChord();
        panel_.releasePerformanceControls();
        processor_.sendAllNotesOff();
    };
    tb.onMasterVolumeChanged = [this](float db) {
        auto s = processor_.getExtendedSettings();
        s.rt.masterVolumeDb = db;
        processor_.applyExtendedSettings(s);
    };
    tb.onLimiterModeChanged = [this](int mode) {
        auto s = processor_.getExtendedSettings();
        s.rt.limiterMode = mode;
        processor_.applyExtendedSettings(s);
    };
    tb.onMasterLockToggled = [this](bool locked) {
        auto s = processor_.getExtendedSettings();
        s.rt.lockMasterSection = locked;
        processor_.applyExtendedSettings(s);
    };
    tb.onTogglePostFx = [this]() { toggleDeepEditorOverlay(); };
    tb.onZoomSelected = [this](float sc) {
        const float eff = (sc <= 0.0f) ? 1.0f : std::clamp(sc, 0.65f, 1.50f);
        setSize(int(std::lround(double(kWidth) * double(eff))),
                int(std::lround(double(kHeight) * double(eff))));
    };
    tb.onOpenSettings = [this]() { toggleExtendedSettingsOverlay(); };
    tb.onRenderWav = [this]() { return processor_.renderPreviewWav(); };
    tb.onRenderMidi = [this]() { return processor_.renderStepSeqMidiClip(); };

    suiteToolbar_ = std::make_unique<suite::SuiteToolbar>(std::move(tb), true, true, false);
    suiteToolbar_->setPostFxTooltip("Open or close the AN1x Visual Editor");
    addAndMakeVisible(*suiteToolbar_);

    panel_.onHoverInfo = [this](const juce::String& name, const juce::String& val,
                                int cc, bool locked, bool learning, const juce::String& desc) {
        if (processor_.midiCc().isLearning())
            return;
        if (name.isEmpty()) hoverBar_.clearInfo();
        else hoverBar_.setInfo(name, val, cc, locked, learning, desc);
    };
    panel_.onScaleRequest = [this](float scale) {
        setSize(int(std::lround(double(kWidth) * double(scale))),
                int(std::lround(double(kHeight) * double(scale))));
    };

    applyUiPreferences(processor_.getExtendedSettings());

    setResizable(true, true);
    getConstrainer()->setFixedAspectRatio(double(kWidth) / double(kHeight));
    setResizeLimits(int(std::lround(double(kWidth) * 0.65)),
                    int(std::lround(double(kHeight) * 0.65)),
                    int(std::lround(double(kWidth) * 1.50)),
                    int(std::lround(double(kHeight) * 1.50)));

    const int savedW = processor_.savedEditorWidth();
    const int savedH = processor_.savedEditorHeight();
    if (savedW >= int(kWidth * 0.65) && savedH >= int(kHeight * 0.65))
        setSize(savedW, savedH);
    else
        setSize(kWidth, kHeight);

    syncFromProcessor();
    startTimerHz(30);
}

OpenAN1xEditor::~OpenAN1xEditor() {
    juce::PopupMenu::dismissAllActiveMenus();
    stopAuditionChord();
    panel_.releasePerformanceControls();
    stopTimer();
}

void OpenAN1xEditor::stopAuditionChord() {
    ++auditionGen_;
    if (!auditionActive_)
        return;
    auditionActive_ = false;
    processor_.triggerAuditionChord(false);
}

void OpenAN1xEditor::applyUiPreferences(const suite::ExtendedSettings& s) {
    uiTheme_ = s.theme;
    qwertyEnabled_ = (processor_.wrapperType == juce::AudioProcessor::wrapperType_Standalone) || s.qwertyCaptureEnabled;
    showHoverBar_ = s.hoverBarEnabled;
    setWantsKeyboardFocus(qwertyEnabled_);
    panel_.setScrollWheelEnabled(s.scrollWheelEnabled);

    const auto th = suite::ToolbarTheme::forTheme(uiTheme_, juce::Colour(0xFF39C5BBu));
    if (suiteToolbar_) suiteToolbar_->setTheme(th);
    hoverBar_.setTheme(th);
    hoverBar_.setVisible(showHoverBar_);
    if (patchBrowser_) patchBrowser_->setTheme(th);
    if (settingsDialog_) settingsDialog_->setTheme(th);
    resized();
}

void OpenAN1xEditor::paint(juce::Graphics& g) {
    g.fillAll(juce::Colour(an1xui::Palette::kChassisEdge));
}

void OpenAN1xEditor::paintOverChildren(juce::Graphics& g) {
    if (!dragOver_) return;
    const auto b = getLocalBounds().toFloat();
    g.setColour(juce::Colour(0xFF0A1424).withAlpha(0.62f));
    g.fillRect(b);
    g.setColour(juce::Colour(an1xui::Palette::kBandTeal));
    g.drawRoundedRectangle(b.reduced(4.0f), 6.0f, 3.0f);

    const auto pill = juce::Rectangle<float>(b.getCentreX() - 220.0f, b.getCentreY() - 28.0f, 440.0f, 56.0f);
    g.setColour(juce::Colour(0xFF101926).withAlpha(0.95f));
    g.fillRoundedRectangle(pill, 8.0f);
    g.setColour(juce::Colour(an1xui::Palette::kBandTeal));
    g.drawRoundedRectangle(pill, 8.0f, 1.5f);
    g.setColour(juce::Colours::white);
    g.setFont(an1xui::fontSemiCondensed(16.0f));
    g.drawFittedText("DROP AN1x ROM (.BIN / .ZIP), .SYX, OR .AN1",
                     pill.reduced(14.0f, 8.0f).toNearestInt(), juce::Justification::centred, 1);
}

void OpenAN1xEditor::resized() {
    const auto b = getLocalBounds();
    if (b.getWidth() >= int(kWidth * 0.65) && b.getHeight() >= int(kHeight * 0.65))
        processor_.setSavedEditorSize(b.getWidth(), b.getHeight());

    const int topH = kToolbarH;
    const int botH = showHoverBar_ ? kHoverH : 0;
    if (suiteToolbar_) suiteToolbar_->setBounds(0, 0, b.getWidth(), topH);
    if (showHoverBar_) hoverBar_.setBounds(0, b.getHeight() - botH, b.getWidth(), botH);

    const int availH = std::max(100, b.getHeight() - topH - botH);
    const int pW = an1xui::An1xPanel::kWidth;
    const int pH = an1xui::An1xPanel::kHeight;
    panel_.setBounds(0, 0, pW, pH);
    const float sx = float(b.getWidth()) / float(pW);
    const float sy = float(availH) / float(pH);
    const float s = std::min(sx, sy);
    const float ox = (float(b.getWidth()) - float(pW) * s) * 0.5f;
    const float oy = float(topH) + (float(availH) - float(pH) * s) * 0.5f;
    panel_.setTransform(juce::AffineTransform::scale(s).translated(ox, oy));
    panel_.setCurrentScale(s);

    const auto overlayBounds = juce::Rectangle<int>(0, topH, b.getWidth(), availH).reduced(14, 10);
    auto fitOverlay = [&overlayBounds](juce::Component* c, int minW, int minH) {
        if (c == nullptr) return;
        c->setTransform({});
        if (overlayBounds.getWidth() >= minW && overlayBounds.getHeight() >= minH) {
            c->setBounds(overlayBounds);
            return;
        }
        const float sc = std::min(static_cast<float>(overlayBounds.getWidth()) / static_cast<float>(minW),
                                  static_cast<float>(overlayBounds.getHeight()) / static_cast<float>(minH));
        const int logicalW = std::max(minW, static_cast<int>(std::floor(static_cast<float>(overlayBounds.getWidth()) / sc)));
        const int logicalH = std::max(minH, static_cast<int>(std::floor(static_cast<float>(overlayBounds.getHeight()) / sc)));
        const float ox = static_cast<float>(overlayBounds.getX())
                       + (static_cast<float>(overlayBounds.getWidth()) - static_cast<float>(logicalW) * sc) * 0.5f;
        const float oy = static_cast<float>(overlayBounds.getY())
                       + (static_cast<float>(overlayBounds.getHeight()) - static_cast<float>(logicalH) * sc) * 0.5f;
        c->setBounds(0, 0, logicalW, logicalH);
        c->setTransform(juce::AffineTransform::scale(sc).translated(ox, oy));
    };
    fitOverlay(patchBrowser_.get(), 860, 414);
    fitOverlay(settingsDialog_.get(), 740, 436);
    fitOverlay(deepEditor_.get(), 820, 420);

    if (resizableCorner != nullptr)
        resizableCorner->setBounds(b.getWidth() - 14, b.getHeight() - 14, 14, 14);
}

void OpenAN1xEditor::syncFromProcessor() {
    panel_.syncFromProcessor();
    const bool isLearning = processor_.midiCc().isLearning();
    if (isLearning) {
        hoverBar_.setInfo(processor_.midiCc().learningDisplayName(), "", -1, false, true,
                          "Listening for incoming MIDI CC (Esc or click banner to cancel)");
        wasLearningHover_ = true;
    }
    if (!isLearning && wasLearningHover_) {
        wasLearningHover_ = false;
        hoverBar_.clearInfo();
    }
    if (!suiteToolbar_) return;
    const auto st = processor_.getUiSnapshot();
    const auto& ext = processor_.getExtendedSettings();
    const auto label = st.romLoaded
        ? juce::String::formatted("%03d ", st.currentVoice + 1) + st.currentVoiceName
        : juce::String("AN1x Standby");
    suiteToolbar_->setPatchDisplay(label, processor_.isPatchDirty());
    suiteToolbar_->setUndoState(processor_.canUndo(), processor_.canRedo());
    suiteToolbar_->setAbState(processor_.abActiveSlot());
    suiteToolbar_->setMasterState(ext.rt.masterVolumeDb, ext.rt.limiterMode, ext.rt.lockMasterSection);
    int voices = st.activeVoices;
    if (voices == 0) {
        voices = static_cast<int>(std::count_if(st.voiceLevels.begin(), st.voiceLevels.end(),
                                                [](float lvl) noexcept { return lvl > 0.01f; }));
    }
    suiteToolbar_->updateTelemetry(st.peakL, st.peakR, st.limiterGrDb, st.clipped, voices, st.cpuLoadPct);
}

void OpenAN1xEditor::timerCallback() {
    syncFromProcessor();
}

void OpenAN1xEditor::setBrowserOverlayVisible(bool show) {
    if (show && (patchBrowser_ == nullptr || !patchBrowser_->isVisible()))
        togglePatchBrowserOverlay();
    else if (!show && patchBrowser_ != nullptr && patchBrowser_->isVisible())
        togglePatchBrowserOverlay();
}

void OpenAN1xEditor::setSettingsOverlayVisible(bool show) {
    if (show && (settingsDialog_ == nullptr || !settingsDialog_->isVisible()))
        toggleExtendedSettingsOverlay();
    else if (!show && settingsDialog_ != nullptr && settingsDialog_->isVisible())
        toggleExtendedSettingsOverlay();
}

void OpenAN1xEditor::toggleDeepEditorOverlay() {
    stopAuditionChord();
    if (patchBrowser_) patchBrowser_->setVisible(false);
    if (settingsDialog_) settingsDialog_->setVisible(false);
    if (deepEditor_ == nullptr) {
        deepEditor_ = std::make_unique<An1xDeepEditorOverlay>(processor_, [this]() {
            if (suiteToolbar_) suiteToolbar_->setPostFxActive(false);
            resized();
        });
        addChildComponent(*deepEditor_);
    }
    const bool show = !deepEditor_->isVisible();
    if (show)
        panel_.releasePerformanceControls();
    deepEditor_->setVisible(show);
    if (suiteToolbar_) suiteToolbar_->setPostFxActive(show);
    if (show) deepEditor_->toFront(true);
    resized();
}

void OpenAN1xEditor::togglePatchBrowserOverlay() {
    if (settingsDialog_) settingsDialog_->setVisible(false);
    if (deepEditor_) {
        deepEditor_->setVisible(false);
        if (suiteToolbar_) suiteToolbar_->setPostFxActive(false);
    }
    if (patchBrowser_ == nullptr) {
        suite::PatchBrowserComponent::Callbacks cb;
        cb.onLoadPatch = [this](const suite::PatchRecord& r) { processor_.loadPatchRecord(r); syncFromProcessor(); };
        cb.onAutoAudition = [this]() {
            const uint64_t gen = ++auditionGen_;
            if (auditionActive_)
                processor_.triggerAuditionChord(false);
            processor_.triggerAuditionChord(true);
            auditionActive_ = true;
            juce::Timer::callAfterDelay(260, [safe = juce::Component::SafePointer<OpenAN1xEditor>(this), gen]() {
                if (safe == nullptr || safe->auditionGen_ != gen)
                    return;
                safe->auditionActive_ = false;
                safe->processor_.triggerAuditionChord(false);
            });
        };
        cb.onStopAudition = [this]() { stopAuditionChord(); };
        cb.onSavePatch = [this](const juce::String& name, const juce::String& bankId) {
            processor_.saveCurrentPatchToUserBank(name, bankId);
            if (patchBrowser_) patchBrowser_->reload();
        };
        cb.onSavePatchAs = cb.onSavePatch;
        cb.onRevertPatch = [this]() { processor_.revertToSavedPatch(); syncFromProcessor(); };
        cb.onInitPatch = [this]() { processor_.initPatch(); syncFromProcessor(); };
        cb.onMutatePatch = [this](float amt) { processor_.mutateCurrentPatch(amt); syncFromProcessor(); };
        cb.onCopyPatch = [this]() { processor_.copyPatchToClipboard(); };
        cb.onPastePatch = [this]() { processor_.pastePatchFromClipboard(); syncFromProcessor(); };
        cb.onImportFiles = [this]() {
            fileChooser_ = std::make_unique<juce::FileChooser>(
                "Import AN1x .an1 / .syx / Patch Pack", juce::File(), "*.an1;*.syx;*.an1xpatch;*.zip");
            juce::Component::SafePointer<OpenAN1xEditor> safe(this);
            fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                                      | juce::FileBrowserComponent::canSelectMultipleItems,
                [safe](const juce::FileChooser& fc) {
                    if (safe == nullptr) return;
                    for (const auto& f : fc.getResults()) safe->processor_.importPatchFile(f);
                    if (safe->patchBrowser_) safe->patchBrowser_->reload();
                });
        };
        cb.onExportSyx = [this]() {
            fileChooser_ = std::make_unique<juce::FileChooser>("Export AN1x Voice Bulk Dump (.syx)", juce::File(), "*.syx");
            juce::Component::SafePointer<OpenAN1xEditor> safe(this);
            fileChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                [safe](const juce::FileChooser& fc) {
                    if (safe == nullptr) return;
                    const auto dest = fc.getResult();
                    if (dest != juce::File()) safe->processor_.exportCurrentVoiceSysex(dest);
                });
        };
        cb.onExportZip = [this]() {
            fileChooser_ = std::make_unique<juce::FileChooser>("Export AN1x Patch Pack (.zip)", juce::File(), "*.zip");
            juce::Component::SafePointer<OpenAN1xEditor> safe(this);
            fileChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                [safe](const juce::FileChooser& fc) {
                    if (safe == nullptr) return;
                    const auto dest = fc.getResult();
                    if (dest != juce::File()) safe->processor_.exportPatchPackZip(dest);
                });
        };
        cb.onCreateUserBank = [this](const juce::String& n) { processor_.createUserPatchBank(n); if (patchBrowser_) patchBrowser_->reload(); };
        cb.onRenameUserBank = [this](const juce::String& id, const juce::String& n) { processor_.renameUserPatchBank(id, n); if (patchBrowser_) patchBrowser_->reload(); };
        cb.onDuplicateUserBank = [this](const juce::String& id) { processor_.duplicateUserPatchBank(id); if (patchBrowser_) patchBrowser_->reload(); };
        cb.onDeleteUserBank = [this](const juce::String& id) { processor_.deleteUserPatchBank(id); if (patchBrowser_) patchBrowser_->reload(); };
        cb.onRescan = [this]() { processor_.rebuildPatchManagerBanks(); };
        cb.onClose = [this]() { stopAuditionChord(); resized(); };

        patchBrowser_ = std::make_unique<suite::PatchBrowserComponent>(processor_.patchManager(), std::move(cb));
        patchBrowser_->setTheme(suite::ToolbarTheme::forTheme(uiTheme_, juce::Colour(0xFF39C5BBu)));
        addChildComponent(*patchBrowser_);
    }
    const bool show = !patchBrowser_->isVisible();
    if (show) {
        panel_.releasePerformanceControls();
        processor_.rebuildPatchManagerBanks();
        patchBrowser_->reload();
    }
    if (!show)
        stopAuditionChord();
    patchBrowser_->setVisible(show);
    if (show) patchBrowser_->toFront(true);
    resized();
}

void OpenAN1xEditor::toggleExtendedSettingsOverlay() {
    stopAuditionChord();
    if (patchBrowser_) patchBrowser_->setVisible(false);
    if (deepEditor_) {
        deepEditor_->setVisible(false);
        if (suiteToolbar_) suiteToolbar_->setPostFxActive(false);
    }
    const bool show = settingsDialog_ == nullptr || !settingsDialog_->isVisible();
    if (!show) {
        settingsDialog_->setVisible(false);
        resized();
        return;
    }
    panel_.releasePerformanceControls();
    suite::ExtendedSettingsDialog::Callbacks cb;
    cb.onSettingsChanged = [this](const suite::ExtendedSettings& s) {
        processor_.applyExtendedSettings(s);
        applyUiPreferences(s);
    };
    cb.onSaveCcProfile = [this](const juce::File& f) { processor_.midiCc().saveProfile(f); };
    cb.onLoadCcProfile = [this](const juce::File& f) { processor_.midiCc().loadProfile(f); };
    cb.onSaveDefaults = [this]() { processor_.getExtendedSettings().saveDefaults("OpenAM-AN1x"); };
    cb.onClose = [this]() { resized(); };

    auto hwInfo = processor_.buildHardwareRomInfo();
    hwInfo.onBrowseRom = [this]() {
        fileChooser_ = std::make_unique<juce::FileChooser>("Select AN1x ROM (.bin / .zip)", juce::File(), "*.bin;*.zip;*.rom");
        juce::Component::SafePointer<OpenAN1xEditor> safe(this);
        fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safe](const juce::FileChooser& fc) {
                if (safe == nullptr) return;
                const auto f = fc.getResult();
                if (f.existsAsFile()) safe->processor_.loadRomFromFile(f, true);
            });
    };
    hwInfo.onBackupNvram = [this]() {
        fileChooser_ = std::make_unique<juce::FileChooser>("Backup AN1x SRAM (.bin)", juce::File(), "*.bin");
        juce::Component::SafePointer<OpenAN1xEditor> safe(this);
        fileChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
            [safe](const juce::FileChooser& fc) {
                if (safe == nullptr) return;
                const auto f = fc.getResult();
                if (f != juce::File()) safe->processor_.exportSramBackup(f);
            });
    };
    hwInfo.onRestoreNvram = [this]() {
        fileChooser_ = std::make_unique<juce::FileChooser>("Restore AN1x SRAM (.bin)", juce::File(), "*.bin");
        juce::Component::SafePointer<OpenAN1xEditor> safe(this);
        fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safe](const juce::FileChooser& fc) {
                if (safe == nullptr) return;
                const auto f = fc.getResult();
                if (f.existsAsFile()) safe->processor_.importSramBackup(f);
            });
    };

    suite::ExtendedSettingsCapabilities caps;
    caps.showQuality = false;
    caps.showSafetyBuffer = false;
    caps.showTurboMidi = false;
    caps.showMulticore = false;
    caps.showOpenGl = false;
    caps.showPitchBendOverride = false;
    caps.showMpe = false;
    caps.showMacros = false;
    caps.showTuningControls = false;
    caps.showVoiceControls = false;
    caps.showVintageDrift = false;
    caps.showVoiceSpread = false;
    caps.showAuthenticDac = false;
    caps.showTooltips = false;
    caps.showKeyboardToggle = false;
    caps.showPostFxTab = false;
    settingsDialog_ = std::make_unique<suite::ExtendedSettingsDialog>(
        processor_.getExtendedSettings(), &processor_.midiCc(), &processor_.mtsClient(),
        hwInfo, std::move(cb), "OpenAM-AN1x", std::move(caps));
    settingsDialog_->setTheme(suite::ToolbarTheme::forTheme(uiTheme_, juce::Colour(0xFF39C5BBu)));
    addChildComponent(*settingsDialog_);
    settingsDialog_->setVisible(true);
    settingsDialog_->toFront(true);
    resized();
}

bool OpenAN1xEditor::keyPressed(const juce::KeyPress& key) {
    if (juce::ModalComponentManager::getInstance()->getNumModalComponents() > 0)
        return false;
    const bool browserOpen = patchBrowser_ != nullptr && patchBrowser_->isVisible();
    const bool settingsOpen = settingsDialog_ != nullptr && settingsDialog_->isVisible();
    const bool deepOpen = deepEditor_ != nullptr && deepEditor_->isVisible();
    const bool textInputActive =
        dynamic_cast<juce::TextEditor*>(juce::Component::getCurrentlyFocusedComponent()) != nullptr;
    if (key == juce::KeyPress::escapeKey) {
        if (processor_.midiCc().isLearning()) {
            processor_.midiCc().cancelLearn();
            syncFromProcessor();
            return true;
        }
        if (browserOpen) {
            setBrowserOverlayVisible(false);
            return true;
        }
        if (settingsOpen) {
            setSettingsOverlayVisible(false);
            return true;
        }
        if (deepOpen) {
            toggleDeepEditorOverlay();
            return true;
        }
        stopAuditionChord();
        panel_.releasePerformanceControls();
        processor_.sendAllNotesOff();
        return true;
    }
    if (browserOpen || settingsOpen || deepOpen || textInputActive)
        return false;
    if (key.getModifiers().isCommandDown() && (key.getKeyCode() == 'Z' || key.getKeyCode() == 'z')) {
        if (key.getModifiers().isShiftDown()) return processor_.performRedo();
        return processor_.performUndo();
    }
    return false;
}

OpenAN1xEditor::DroppedFilePlan OpenAN1xEditor::classifyDroppedFiles(const juce::StringArray& files) {
    DroppedFilePlan plan;
    for (const auto& f : files) {
        const juce::File file(f);
        if (file.hasFileExtension(".bin;.zip;.rom")) {
            plan.romFiles.add(f);
            continue;
        }
        if (file.hasFileExtension(".syx;.an1")) {
            plan.sysexFiles.add(f);
        }
    }
    return plan;
}

bool OpenAN1xEditor::isInterestedInFileDrag(const juce::StringArray& files) {
    const auto plan = classifyDroppedFiles(files);
    return !plan.romFiles.isEmpty() || !plan.sysexFiles.isEmpty();
}

void OpenAN1xEditor::filesDropped(const juce::StringArray& files, int, int) {
    dragOver_ = false;
    const auto plan = classifyDroppedFiles(files);
    for (const auto& f : plan.romFiles)
        processor_.loadRomFromFile(juce::File(f), true);
    for (const auto& f : plan.sysexFiles) {
        const juce::File file(f);
        if (file.hasFileExtension(".an1")) processor_.loadAn1File(file);
        else processor_.loadSysexFromFile(file);
    }
    if (!plan.romFiles.isEmpty() || !plan.sysexFiles.isEmpty())
        panel_.clearPreviewOverride();
    syncFromProcessor();
    repaint();
}
