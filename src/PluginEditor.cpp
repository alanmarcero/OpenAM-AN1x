/* SPDX-License-Identifier: MPL-2.0 */
#include "PluginEditor.h"
#include <algorithm>
#include <cmath>

using SwitchId = openan1x::AN1xBoard::SwitchId;

namespace an1xui {

namespace {

// Verified against 1997 Yamaha AN1x front panel & AN1xBoard::LedId ordering:
//   LedId indices: 0=PtLfo, 1=SyncFm, 2=Vco1, 3=Vco2, 4=MixVcf, 5=Vcf, 6=Vca, 7=Assign
struct GroupTileSpec {
    const char* label;
    SwitchId sw;
    int ledIndex;
    uint32_t bg;
    uint32_t ink;
};

static constexpr std::array<GroupTileSpec, 8> kGroupTiles = {{
    { "SYNC/FM", SwitchId::SyncFm, 1, Palette::kBandDark,  Palette::kSilkWhite },
    { "PEG/LFO", SwitchId::PtLfo,  0, Palette::kBandDark,  Palette::kSilkWhite },
    { "VCO 1",   SwitchId::Vco1,   2, Palette::kBandBlue,  Palette::kSilkWhite },
    { "VCO 2",   SwitchId::Vco2,   3, Palette::kBandBlue,  Palette::kSilkWhite },
    { "VCF",     SwitchId::Vcf,    5, Palette::kBandTeal,  Palette::kSilkDark  },
    { "MIX/VCF", SwitchId::MixVcf, 4, Palette::kBandTeal,  Palette::kSilkDark  },
    { "VCA",     SwitchId::Vca,    6, Palette::kBandWhite, Palette::kSilkDark  },
    { "ASSIGN",  SwitchId::Assign, 7, Palette::kBandGold,  Palette::kSilkDark  },
}};

// Authentic 64-parameter 1997 Yamaha AN1x knob silkscreen matrix (8 knobs x 8 groups)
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
    { "Algorithm",   "PEG Decay",  "Wave",      "Wave",      "Attack",      "VCO1\nLevel",  "Attack",   "ASSIGN 1" },
    { "Sync Pitch",  "PEG Depth",  "Pitch",     "Pitch",     "Decay",       "VCO2\nLevel",  "Decay",    "ASSIGN 2" },
    { "Sync Depth",  "PEG Sw",     "Fine",      "Fine",      "Sustain",     "Ring\nMod",    "Sustain",  "ASSIGN 3" },
    { "Sync Src",    "Port Time",  "Edge",      "Edge",      "Release",     "Noise\nLevel", "Release",  "ASSIGN 4" },
    { "Sync Pmod",   "LFO1 Wave",  "PW",        "PW",        "VCF\nCutoff", "HPF",          "Feedback", "ASSIGN 5" },
    { "FM Depth",    "LFO1 Spd",   "PWM\nDep",  "PWM\nDep",  "Reso",        "VCF\nType",    "Volume",   "ASSIGN 6" },
    { "FM Src1",     "LFO1 Dly",   "PWM\nSrc",  "PWM\nSrc",  "FEG\nDepth",  "Fmod\nDep",    "Amod Dep", "ASSIGN 7" },
    { "FM Src2",     "LFO2 Spd",   "Pmod\nDep", "Pmod\nDep", "Vel\nSens",   "Key\nTrack",   "Vel Sens", "ASSIGN 8" },
}};

struct KeypadSpec {
    const char* keyLabel;
    const char* topLegend;
    const char* botLegend;
    SwitchId sw;
};

static constexpr std::array<KeypadSpec, 12> kKeypadSpecs = {{
    { "7", "VWX",    "",          SwitchId::Ten7  },
    { "8", "YZ,.",   "",          SwitchId::Ten8  },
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

static constexpr std::array<SwitchId, 6> kRotarySwitches = {
    SwitchId::Rota1, SwitchId::Rota2, SwitchId::Rota3,
    SwitchId::Rota4, SwitchId::Rota5, SwitchId::Rota6
};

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
        const int cur = processor_.getCurrentProgram();
        processor_.setCurrentProgram((cur + 127) % 128);
        syncFromProcessor();
    };
    addAndMakeVisible(*prevVoiceBtn_);

    nextVoiceBtn_ = std::make_unique<An1xButton>(">", An1xButton::Style::NavArrow);
    nextVoiceBtn_->setTooltip("Next Voice (MIDI Program Change)");
    nextVoiceBtn_->onClick = [this] {
        const int cur = processor_.getCurrentProgram();
        processor_.setCurrentProgram((cur + 1) % 128);
        syncFromProcessor();
    };
    addAndMakeVisible(*nextVoiceBtn_);

    loadRomBtn_ = std::make_unique<An1xButton>("LOAD ROM", An1xButton::Style::UtilitySwitch);
    loadRomBtn_->setTooltip("Load Yamaha AN1x v1.04 1 MB OS ROM (.bin, .zip, or .syx)");
    loadRomBtn_->onClick = [this] { openRomChooser(); };
    addAndMakeVisible(*loadRomBtn_);

    factoryBtn_ = std::make_unique<An1xButton>("FACTORY", An1xButton::Style::UtilitySwitch);
    factoryBtn_->setTooltip("Restore all 128 Factory Voices & Patterns into SRAM");
    factoryBtn_->onClick = [this] { processor_.triggerFactoryReset(); syncFromProcessor(); };
    addAndMakeVisible(*factoryBtn_);

    diagBtn_ = std::make_unique<An1xButton>("TEST", An1xButton::Style::UtilitySwitch);
    diagBtn_->setTooltip("Boot Yamaha AN1x Factory Diagnostic Test Mode (0 + - + +)");
    diagBtn_->onClick = [this] { processor_.triggerDiagnosticMode(); syncFromProcessor(); };
    addAndMakeVisible(*diagBtn_);

    chordBtn_ = std::make_unique<An1xButton>("CHORD", An1xButton::Style::UtilitySwitch);
    chordBtn_->setTooltip("Hold to audition a lush Am7 chord through real Dual-VOP3 silicon");
    chordBtn_->onStateChange = [this](bool down) { processor_.triggerAuditionChord(down); };
    addAndMakeVisible(*chordBtn_);

    fxToggleBtn_ = std::make_unique<An1xButton>("FX ON", An1xButton::Style::UtilitySwitch);
    fxToggleBtn_->setTooltip("Toggle Yamaha YSS233 MDSP Stereo Effects (Variation, Delay, Reverb, EQ)");
    fxToggleBtn_->setActive(true);
    fxToggleBtn_->onClick = [this] {
        if (auto* p = processor_.apvts.getParameter("fx_enabled")) {
            const bool cur = p->getValue() > 0.5f;
            p->setValueNotifyingHost(cur ? 0.0f : 1.0f);
            syncFromProcessor();
        }
    };
    addAndMakeVisible(*fxToggleBtn_);

    panicBtn_ = std::make_unique<An1xButton>("PANIC", An1xButton::Style::UtilitySwitch);
    panicBtn_->setTooltip("All Notes Off / Silence all 10 VOP3 voices");
    panicBtn_->onClick = [this] { processor_.sendAllNotesOff(); syncFromProcessor(); };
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

    // Left Inlay: Authentic Recessed VOLUME Knob + SCENE 1/2
    masterSlider_.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    masterSlider_.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    masterSlider_.setDoubleClickReturnValue(true, 1.0);
    masterSlider_.getProperties().set("drawTicks", true);
    masterSlider_.setTooltip("Master Output Volume");
    masterSlider_.onValueChange = [this] { repaint(); };
    addAndMakeVisible(masterSlider_);
    masterAttach_ = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor_.apvts, "master_volume", masterSlider_);

    scene2Btn_ = std::make_unique<An1xButton>("2", An1xButton::Style::ScenePill);
    scene2Btn_->setTooltip("Scene 2 — toggle or morph with Scene 1");
    bindHardwareSwitch(scene2Btn_, SwitchId::Scene2);
    addAndMakeVisible(*scene2Btn_);

    scene1Btn_ = std::make_unique<An1xButton>("1", An1xButton::Style::ScenePill);
    scene1Btn_->setTooltip("Scene 1 — primary scene snapshot");
    bindHardwareSwitch(scene1Btn_, SwitchId::Scene1);
    addAndMakeVisible(*scene1Btn_);

    // 8 Control Matrix Knobs
    for (int i = 0; i < 8; ++i) {
        auto& k = knobs_[size_t(i)];
        k.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        k.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
        k.setDoubleClickReturnValue(true, 0.5);
        k.setTooltip("AN1x Control Knob " + juce::String(i + 1) + " (10-bit ADC)");
        k.onValueChange = [this, i] {
            lastMovedKnob_ = i;
            processor_.setHardwareKnob(i, float(knobs_[size_t(i)].getValue()));
            repaint();
        };
        addAndMakeVisible(k);
        knobAttachments_[size_t(i)] = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
            processor_.apvts, "knob_" + juce::String(i + 1), k);
    }

    // 8 Color-Coded Knob Parameter Group Tiles + Transreflective Sage-Green LCD
    for (int i = 0; i < 8; ++i) {
        const auto& spec = kGroupTiles[size_t(i)];
        groupBtns_[size_t(i)] = std::make_unique<An1xButton>(spec.label, An1xButton::Style::GroupTile);
        groupBtns_[size_t(i)]->setTileColour(juce::Colour(spec.bg), juce::Colour(spec.ink));
        bindHardwareSwitch(groupBtns_[size_t(i)], spec.sw);
        addAndMakeVisible(*groupBtns_[size_t(i)]);
    }

    lcdView_.setTooltip("Click to browse all 128 AN1x Factory & User Voices");
    lcdView_.onClick = [this] { openPatchBrowser(&lcdView_); };
    addAndMakeVisible(lcdView_);

    // Center-right Program Change 4x3 Keypad + 2x2 Performance Switches
    for (int i = 0; i < 12; ++i) {
        keypadBtns_[size_t(i)] = std::make_unique<An1xButton>(kKeypadSpecs[size_t(i)].keyLabel,
                                                              An1xButton::Style::KeypadPill);
        bindHardwareSwitch(keypadBtns_[size_t(i)], kKeypadSpecs[size_t(i)].sw);
        addAndMakeVisible(*keypadBtns_[size_t(i)]);
    }

    portaBtn_ = std::make_unique<An1xButton>("", An1xButton::Style::PerfPill);
    portaBtn_->setTooltip("Portamento On/Off");
    bindHardwareSwitch(portaBtn_, SwitchId::Portamento);
    addAndMakeVisible(*portaBtn_);

    layerBtn_ = std::make_unique<An1xButton>("", An1xButton::Style::PerfPill);
    layerBtn_->setTooltip("Layer / Split / Unison Mode");
    bindHardwareSwitch(layerBtn_, SwitchId::Layer);
    addAndMakeVisible(*layerBtn_);

    storeBtn_ = std::make_unique<An1xButton>("", An1xButton::Style::PerfPill);
    storeBtn_->setTooltip("Store Voice to Battery-Backed SRAM");
    bindHardwareSwitch(storeBtn_, SwitchId::Store);
    addAndMakeVisible(*storeBtn_);

    arpSeqBtn_ = std::make_unique<An1xButton>("", An1xButton::Style::PerfPill);
    arpSeqBtn_->setTooltip("Arpeggiator / 16-Step Sequencer On/Off");
    bindHardwareSwitch(arpSeqBtn_, SwitchId::ArpSeq);
    addAndMakeVisible(*arpSeqBtn_);

    // Far-right Interactive 6-Position Edit Rotary Selector
    editRotary_.onSelect = [this](int pos) {
        const auto sw = kRotarySwitches[size_t(std::clamp(pos, 0, 5))];
        processor_.setPanelSwitch(sw, true);
        processor_.setPanelSwitch(sw, false);
        syncFromProcessor();
    };
    addAndMakeVisible(editRotary_);

    // Bottom-left authentic performance wing + 61-key synthesizer keybed
    pitchWheel_.setTooltip("Pitch Bend Wheel (spring-return to center)");
    modWheel_.setTooltip("Modulation Wheel (MIDI CC 1 / Scene Morph)");
    pitchWheel_.onChange = [this](float v) { processor_.setPitchBendWheel(v); };
    modWheel_.onChange   = [this](float v) { processor_.setModWheel(v); };
    ribbon_.onTouch      = [this](float x, float z, bool t) { processor_.setRibbonController(x, z, t); };
    addAndMakeVisible(ribbon_);
    addAndMakeVisible(pitchWheel_);
    addAndMakeVisible(modWheel_);
    addAndMakeVisible(keyboard_);

    setSize(kWidth, kHeight);
    syncFromProcessor();
}

An1xPanel::~An1xPanel() {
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

void An1xPanel::bindHardwareSwitch(std::unique_ptr<An1xButton>& btn, SwitchId sw) {
    btn->onStateChange = [this, sw](bool down) {
        processor_.setPanelSwitch(sw, down);
        syncFromProcessor();
    };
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

    // Zone A1: Left Vertical Column - VOLUME + SCENE 1/2
    masterSlider_.setBounds(46, 99, 58, 58);
    scene2Btn_->setBounds(62, 226, 36, 18);
    scene1Btn_->setBounds(62, 272, 36, 18);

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
    const int tileX = 574, tileY = 98, tileW = 71, tileH = 49, tileGx = 6, tileGy = 10;
    for (int i = 0; i < 8; ++i) {
        const int r = i / 2;
        const int c = i % 2;
        groupBtns_[size_t(i)]->setBounds(tileX + c * (tileW + tileGx), tileY + r * (tileH + tileGy), tileW, tileH);
    }
    lcdView_.setBounds(732, 98, 172, 226);

    // Zone C: Center-Right Program Change 4x3 Keypad + 2x2 Performance Keys
    const int kpX = 926, kpY = 106, kpW = 46, kpH = 22, kpGx = 9, kpGy = 15;
    for (int i = 0; i < 12; ++i) {
        const int r = i / 3;
        const int c = i % 3;
        keypadBtns_[size_t(i)]->setBounds(kpX + c * (kpW + kpGx), kpY + r * (kpH + kpGy), kpW, kpH);
    }

    portaBtn_->setBounds(926, 271, 72, 20);
    layerBtn_->setBounds(1010, 271, 72, 20);
    storeBtn_->setBounds(926, 307, 72, 20);
    arpSeqBtn_->setBounds(1010, 307, 72, 20);

    // Zone D: Far-Right 6-Position Edit Rotary Selector + Signal Flow Schematic
    editRotary_.setBounds(1098, 108, 214, 98);
    schematicRect_ = { 1096.0f, 214.0f, 216.0f, 122.0f };

    // Bottom Deck: Authentic Left Cheek Bay (Ribbon + Symmetrically Centered Pitch/Mod Wheels) + 61-Key Keyboard
    ribbon_.setBounds(34, 382, 140, 44);
    pitchWheel_.setBounds(40, 434, 60, 152);
    modWheel_.setBounds(104, 434, 68, 152);
    keyboard_.setBounds(194, 376, kWidth - 218, 214);
}

std::vector<juce::Rectangle<int>> An1xPanel::getInteractiveChildBounds() const {
    std::vector<juce::Rectangle<int>> out;
    auto push = [&](const juce::Component& c) { out.push_back(c.getBounds()); };
    push(*prevVoiceBtn_); push(*nextVoiceBtn_);
    push(*loadRomBtn_); push(*factoryBtn_); push(*diagBtn_);
    push(*chordBtn_); push(*fxToggleBtn_); push(*panicBtn_);
    for (const auto& s : scaleBtns_) push(*s);
    push(masterSlider_); push(*scene1Btn_); push(*scene2Btn_);
    for (const auto& k : knobs_) push(k);
    for (const auto& b : groupBtns_) push(*b);
    push(lcdView_);
    for (const auto& b : keypadBtns_) push(*b);
    push(*portaBtn_); push(*layerBtn_); push(*storeBtn_); push(*arpSeqBtn_);
    push(editRotary_);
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

void An1xPanel::syncFromProcessor() {
    if (previewOverride_) return;
    snap_ = processor_.getUiSnapshot();

    AN1xLcdView::State ls;
    ls.text           = snap_.lcdText;
    ls.cgram          = snap_.cgram;
    ls.displayOn      = snap_.displayOn;
    ls.romLoaded      = snap_.romLoaded;
    ls.scene1         = snap_.ledScene1;
    ls.scene2         = snap_.ledScene2;
    ls.dualVop3       = snap_.dualVop3;
    ls.fxActive       = processor_.apvts.getRawParameterValue("fx_enabled")->load() > 0.5f;
    ls.voiceNum       = snap_.currentVoice;
    ls.activeKnobNorm = float(knobs_[size_t(std::clamp(lastMovedKnob_, 0, 7))].getValue());
    ls.toast          = snap_.statusToast;
    ls.variType       = snap_.variType;
    ls.variWet        = snap_.variWet;
    ls.delayLvl       = snap_.delayLvl;
    ls.revLvl         = snap_.revLvl;
    lcdView_.setState(ls);

    for (int i = 0; i < 8; ++i) {
        const int ledIdx = kGroupTiles[size_t(i)].ledIndex;
        groupBtns_[size_t(i)]->setLedLit(snap_.ledKnobGroup[size_t(ledIdx)]);
    }

    fxToggleBtn_->setLabel(ls.fxActive ? "FX ON" : "FX OFF");
    fxToggleBtn_->setActive(ls.fxActive);
    repaint();
}

void An1xPanel::applyPreviewSnapshot(const OpenAN1xProcessor::UiSnapshot& snap,
                                     const std::array<float, 8>& knobValues) {
    previewOverride_ = true;
    snap_ = snap;
    for (int i = 0; i < 8; ++i) {
        knobs_[size_t(i)].setValue(knobValues[size_t(i)], juce::dontSendNotification);
    }
    masterSlider_.setValue(0.92, juce::dontSendNotification);

    AN1xLcdView::State ls;
    ls.text           = snap_.lcdText;
    ls.cgram          = snap_.cgram;
    ls.displayOn      = snap_.displayOn;
    ls.romLoaded      = snap_.romLoaded;
    ls.scene1         = snap_.ledScene1;
    ls.scene2         = snap_.ledScene2;
    ls.dualVop3       = snap_.dualVop3;
    ls.fxActive       = true;
    ls.voiceNum       = snap_.currentVoice;
    ls.activeKnobNorm = knobValues[5];
    ls.toast          = snap_.statusToast;
    ls.variType       = snap_.variType;
    ls.variWet        = snap_.variWet;
    ls.delayLvl       = snap_.delayLvl;
    ls.revLvl         = snap_.revLvl;
    lcdView_.setState(ls);

    for (int i = 0; i < 8; ++i) {
        const int ledIdx = kGroupTiles[size_t(i)].ledIndex;
        groupBtns_[size_t(i)]->setLedLit(snap_.ledKnobGroup[size_t(ledIdx)]);
    }
    fxToggleBtn_->setLabel("FX ON");
    fxToggleBtn_->setActive(true);
    repaint();
}

void An1xPanel::mouseDown(const juce::MouseEvent& e) {
    const auto clickArea = presetBarRect_.withTrimmedRight(52.0f);
    if (!clickArea.contains(e.position)) return;
    if (snap_.romLoaded) {
        openPatchBrowser(this);
        return;
    }
    openRomChooser();
}

void An1xPanel::openRomChooser() {
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Select Yamaha AN1x v1.04 OS ROM (.bin or .zip)",
        juce::File::getSpecialLocation(juce::File::userHomeDirectory).getChildFile("Downloads"),
        "*.bin;*.zip;*.rom;*.syx");

    fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [this](const juce::FileChooser& fc) {
            const auto f = fc.getResult();
            if (!f.existsAsFile()) return;
            if (f.hasFileExtension(".syx")) {
                processor_.loadSysexFromFile(f);
            }
            if (!f.hasFileExtension(".syx")) {
                processor_.loadRomFromFile(f, true);
            }
            previewOverride_ = false;
            syncFromProcessor();
        });
}

void An1xPanel::openPatchBrowser(juce::Component* target) {
    const auto names = processor_.getAllVoiceNames();
    const int current = processor_.getCurrentProgram();

    juce::PopupMenu root;
    root.addSectionHeader("Yamaha AN1x - 128 Voices (Live SRAM)");
    for (int bank = 0; bank < 8; ++bank) {
        juce::PopupMenu sub;
        const int start = bank * 16;
        for (int i = 0; i < 16; ++i) {
            const int idx = start + i;
            sub.addItem(idx + 1, names[size_t(idx)], true, idx == current);
        }
        root.addSubMenu(juce::String::formatted("Voices %03d - %03d", start + 1, start + 16), sub);
    }

    root.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(target),
        [this](int res) {
            if (res < 1 || res > 128) return;
            processor_.setCurrentProgram(res - 1);
            syncFromProcessor();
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
    g.setColour(juce::Colour(0xFF2E3848));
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
// Molded Matte-Blue 1997 Yamaha AN1x Chassis
// -----------------------------------------------------------------------------

void An1xPanel::drawMoldedBlueChassis(juce::Graphics& g) const {
    const auto body = juce::Rectangle<float>(0.0f, 38.0f, float(kWidth), float(kHeight - 38));

    // Signature matte metallic slate-indigo Yamaha AN1x enclosure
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
        g.setColour(juce::Colours::black.withAlpha(0.34f));
        g.drawHorizontalLine(364, 22.0f, 1004.0f);
        g.setColour(juce::Colours::white.withAlpha(0.12f));
        g.drawHorizontalLine(365, 22.0f, 1004.0f);

        // Authentic Yamaha AN1x raised angled chamfer ledge over the upper right keyboard octave
        juce::Path ledge;
        ledge.startNewSubPath(1002.0f, 366.0f);
        ledge.lineTo(1018.0f, 354.0f);
        ledge.lineTo(float(kWidth - 22), 354.0f);
        ledge.lineTo(float(kWidth - 22), 374.0f);
        ledge.lineTo(1002.0f, 374.0f);
        ledge.closeSubPath();

        juce::ColourGradient ledgeGrad(juce::Colour(0xFF3E5E93), 0.0f, 354.0f,
                                       juce::Colour(0xFF1A2D4E), 0.0f, 374.0f, false);
        g.setGradientFill(ledgeGrad);
        g.fillPath(ledge);
        g.setColour(juce::Colours::white.withAlpha(0.22f));
        g.drawLine(1018.0f, 355.0f, float(kWidth - 22), 355.0f, 1.1f);
        g.drawLine(1003.0f, 366.0f, 1018.0f, 355.0f, 1.1f);
    }

    // Subtle molded chamfer line dividing bottom-left wheel bay from keybed recess
    g.setColour(juce::Colours::black.withAlpha(0.45f));
    g.drawVerticalLine(188, 368.0f, 594.0f);
    g.setColour(juce::Colours::white.withAlpha(0.10f));
    g.drawVerticalLine(189, 368.0f, 594.0f);

    // Recessed black keybed surround framing the 61-key keyboard
    const auto keyWell = juce::Rectangle<float>(190.0f, 370.0f, float(kWidth - 210), 222.0f);
    g.setColour(juce::Colour(0xFF06090F));
    g.fillRoundedRectangle(keyWell, 3.0f);
    // Faint dark shadow strip directly behind rear key edge
    g.setColour(juce::Colour(0xFF381016));
    g.fillRect(194.0f, 373.0f, float(kWidth - 218), 3.0f);

    // Molded matte-blue front chassis rail along bottom edge under keys & wheels (y = 590..610)
    {
        juce::ColourGradient botRail(juce::Colour(0xFF2D4875), 0.0f, 590.0f,
                                     juce::Colour(0xFF14223C), 0.0f, float(kHeight), false);
        g.setGradientFill(botRail);
        g.fillRect(18.0f, 590.0f, float(kWidth - 36), 20.0f);
        g.setColour(juce::Colours::white.withAlpha(0.16f));
        g.drawHorizontalLine(591, 22.0f, float(kWidth - 22));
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
    g.setColour(juce::Colour(0xFF1C273B));
    g.fillRoundedRectangle(card.expanded(0.5f), 2.5f);

    // Band 0: Dark charcoal SYNC/FM | PEG/LFO
    g.setColour(juce::Colour(Palette::kBandDark));
    g.fillRect(b0L);
    g.fillRect(b0R);

    // Band 1: Medium steel-blue VCO1 | VCO2
    g.setColour(juce::Colour(Palette::kBandBlue));
    g.fillRect(b1);

    // Band 2: Iconic 1997 Yamaha seafoam-teal VCF | MIX/VCF
    g.setColour(juce::Colour(Palette::kBandTeal));
    g.fillRect(b2);

    // Band 3 Left: Warm off-white VCA + Band 4 Full: Warm champagne gold-ochre ASSIGN
    g.setColour(juce::Colour(Palette::kBandWhite));
    g.fillRect(b3L);
    g.setColour(juce::Colour(Palette::kBandGold));
    g.fillRect(b3R);
    g.fillRect(b4);

    // Highlight active parameter group cell with a crisp subtle frame so DAW editing is effortless
    auto drawActiveCell = [&](juce::Rectangle<float> r, juce::Colour fillCol, juce::Colour frameCol) {
        g.setColour(fillCol);
        g.fillRect(r);
        g.setColour(frameCol);
        g.drawRect(r.reduced(0.5f), 1.35f);
    };
    if (activeGroup == 1) drawActiveCell(b0L, juce::Colours::white.withAlpha(0.10f), juce::Colours::white.withAlpha(0.88f));
    if (activeGroup == 0) drawActiveCell(b0R, juce::Colours::white.withAlpha(0.10f), juce::Colours::white.withAlpha(0.88f));
    if (activeGroup == 2) drawActiveCell(b1.withWidth(halfW), juce::Colours::white.withAlpha(0.10f), juce::Colours::white.withAlpha(0.88f));
    if (activeGroup == 3) drawActiveCell(b1.withLeft(x + halfW), juce::Colours::white.withAlpha(0.10f), juce::Colours::white.withAlpha(0.88f));
    if (activeGroup == 5) drawActiveCell(b2.withWidth(halfW), juce::Colours::white.withAlpha(0.20f), juce::Colours::white.withAlpha(0.92f));
    if (activeGroup == 4) drawActiveCell(b2.withLeft(x + halfW), juce::Colours::white.withAlpha(0.20f), juce::Colours::white.withAlpha(0.92f));
    if (activeGroup == 6) drawActiveCell(b3L, juce::Colours::white.withAlpha(0.22f), juce::Colour(0xFF102030));
    if (activeGroup == 7) drawActiveCell(b4, juce::Colours::white.withAlpha(0.16f), juce::Colour(0xFF281D08));

    // Crisp silkscreen parameter labels in left & right lanes clear of the 42px knob center
    auto drawSideLabel = [&](juce::Rectangle<float> area, const char* text, juce::Colour col,
                             juce::Justification just, float fontSize) {
        g.setColour(col);
        g.setFont(fontCondensed(fontSize));
        g.drawFittedText(text, area.toNearestInt(), just, 2, 0.85f);
    };

    const juce::Colour whiteInk = juce::Colour(Palette::kSilkWhite);
    const juce::Colour darkInk  = juce::Colour(Palette::kSilkDark);

    // Band 0 (above knob — full left & right width)
    drawSideLabel(b0L.reduced(2.0f, 1.0f), leg.syncFm, whiteInk.withAlpha(activeGroup == 1 ? 1.0f : 0.88f),
                  juce::Justification::centredLeft, 9.0f);
    drawSideLabel(b0R.reduced(2.0f, 1.0f), leg.pegLfo, whiteInk.withAlpha(activeGroup == 0 ? 1.0f : 0.88f),
                  juce::Justification::centredRight, 9.0f);

    // Band 1 & Band 2 flank the 42px knob (30px crisp side column on each side!)
    const float flankW = 30.0f;
    drawSideLabel({ x + 2.0f, b1.getY() + 1.0f, flankW, b1.getHeight() - 2.0f },
                  leg.vco1, whiteInk.withAlpha(activeGroup == 2 ? 1.0f : 0.90f),
                  juce::Justification::centredLeft, 8.6f);
    drawSideLabel({ x + w - flankW - 2.0f, b1.getY() + 1.0f, flankW, b1.getHeight() - 2.0f },
                  leg.vco2, whiteInk.withAlpha(activeGroup == 3 ? 1.0f : 0.90f),
                  juce::Justification::centredRight, 8.6f);

    drawSideLabel({ x + 2.0f, b2.getY() + 1.0f, flankW, b2.getHeight() - 2.0f },
                  leg.vcf, darkInk, juce::Justification::centredLeft, 8.6f);
    drawSideLabel({ x + w - flankW - 2.0f, b2.getY() + 1.0f, flankW, b2.getHeight() - 2.0f },
                  leg.mixVcf, darkInk, juce::Justification::centredRight, 8.6f);

    // Band 3 left (VCA white bar)
    drawSideLabel(b3L.reduced(3.0f, 1.0f), leg.vca, darkInk, juce::Justification::centredLeft, 9.2f);

    // Band 4 bottom gold strip: show ASSIGN 1..8 normally, or live 0..127 value while dragging/hovering knob!
    if (knobs_[size_t(idx)].isMouseOverOrDragging()) {
        const int v127 = int(std::lround(knobs_[size_t(idx)].getValue() * 127.0));
        g.setColour(juce::Colour(0xFF111824));
        g.fillRoundedRectangle(b4.reduced(16.0f, 3.0f), 2.5f);
        g.setColour(juce::Colour(Palette::kLogoGoldHi));
        g.setFont(fontSemiCondensed(11.0f));
        g.drawText(juce::String(v127), b4.toNearestInt(), juce::Justification::centred);
        return;
    }
    drawSideLabel(b4.reduced(2.0f, 1.0f), leg.assign, darkInk, juce::Justification::centred, 10.2f);
}

void An1xPanel::drawLeftInlayAndKnobs(juce::Graphics& g, int activeGroup) const {
    // Authentic lighter slate-blue L-inlay graphic panel extending behind left side of black display bezel
    const auto inlay = juce::Rectangle<float>(28.0f, 62.0f, 588.0f, 282.0f);
    g.setColour(juce::Colour(Palette::kInlayBg));
    g.fillRoundedRectangle(inlay, 3.0f);
    g.setColour(juce::Colour(Palette::kInlayBorder));
    g.drawRoundedRectangle(inlay, 3.0f, 1.0f);

    // VOLUME recessed black square pocket (x = 38..112, y = 72..196)
    const auto volBox = juce::Rectangle<float>(38.0f, 72.0f, 74.0f, 126.0f);
    g.setColour(juce::Colour(Palette::kBezelBlack));
    g.fillRoundedRectangle(volBox, 3.0f);
    g.setColour(juce::Colour(Palette::kBezelRim));
    g.drawRoundedRectangle(volBox, 3.0f, 0.9f);

    g.setColour(juce::Colour(Palette::kSilkWhite).withAlpha(0.92f));
    g.setFont(fontCondensed(10.5f));
    g.drawText("VOLUME", int(volBox.getX()), int(volBox.getBottom() - 24.0f), int(volBox.getWidth()), 14,
               juce::Justification::centred);

    if (masterSlider_.isMouseOverOrDragging()) {
        const int pct = int(std::lround(masterSlider_.getValue() * 100.0));
        g.setColour(juce::Colour(Palette::kLogoGoldHi));
        g.setFont(fontCondensed(9.5f));
        g.drawText(juce::String(pct) + "%", int(volBox.getX()), int(volBox.getY() + 4.0f),
                   int(volBox.getWidth()), 12, juce::Justification::centred);
    }

    // SCENE deep navy-slate block below VOLUME (x = 38..112, y = 206..334)
    const auto sceneBox = juce::Rectangle<float>(38.0f, 206.0f, 74.0f, 128.0f);
    g.setColour(juce::Colour(Palette::kSceneBg));
    g.fillRoundedRectangle(sceneBox, 3.0f);
    g.setColour(juce::Colour(0xFF1A2A47));
    g.drawRoundedRectangle(sceneBox, 3.0f, 0.9f);

    // Physical glowing crimson-red round LEDs to the left of Scene 2 (top) & Scene 1 (bottom)
    drawRoundLed(g, 50.0f, 235.0f, 4.0f, juce::Colour(Palette::kLedRed), snap_.ledScene2, 1.0f);
    drawRoundLed(g, 50.0f, 281.0f, 4.0f, juce::Colour(Palette::kLedRed), snap_.ledScene1, 1.0f);

    // Authentic right-hand CTRL bracket linking Scene 2 and Scene 1
    g.setColour(juce::Colour(Palette::kSilkWhite).withAlpha(0.65f));
    g.drawLine(101.0f, 235.0f, 105.0f, 235.0f, 1.0f);
    g.drawLine(105.0f, 235.0f, 105.0f, 249.0f, 1.0f);
    g.drawLine(105.0f, 267.0f, 105.0f, 281.0f, 1.0f);
    g.drawLine(101.0f, 281.0f, 105.0f, 281.0f, 1.0f);
    g.setFont(fontCondensed(8.5f));
    g.drawText("CTRL", 92, 251, 20, 14, juce::Justification::centred);

    g.setColour(juce::Colour(Palette::kSilkWhite).withAlpha(0.92f));
    g.setFont(fontCondensed(10.5f));
    g.drawText("SCENE", int(sceneBox.getX()), int(sceneBox.getBottom() - 22.0f), int(sceneBox.getWidth()), 14,
               juce::Justification::centred);

    // All 8 authentic 4-color horizontal banded Knob Cards
    for (int i = 0; i < 8; ++i) {
        drawKnobCard(g, i, knobCardRects_[size_t(i)], activeGroup);
    }
}

// -----------------------------------------------------------------------------
// Zone B: Unified Matte-Black Bezel (Knob Parameter Group + LCD + MDSP FX)
// -----------------------------------------------------------------------------

void An1xPanel::drawDisplayBezel(juce::Graphics& g) const {
    // Flush top & bottom with Volume/Scene and 8 Knob Cards (y = 72..334)
    const auto bezel = juce::Rectangle<float>(564.0f, 72.0f, 350.0f, 262.0f);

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
    g.drawText("KNOB PARAMETER GROUP", 574, 79, 150, 14, juce::Justification::centredLeft);

    // Subtle right header over the LCD window
    g.setColour(juce::Colour(Palette::kSilkMuted).withAlpha(0.62f));
    g.setFont(fontCondensed(9.0f));
    g.drawText("AN1x OS v1.04", 732, 79, 172, 14, juce::Justification::centredRight);
}

// -----------------------------------------------------------------------------
// Zone C: YAMAHA Wordmark, Program Change Keypad & 2x2 Performance Legends
// -----------------------------------------------------------------------------

void An1xPanel::drawKeypadAndPerfLegends(juce::Graphics& g) const {
    // Crisp bold wide YAMAHA wordmark above Program Change keypad (matching real AN1x placement)
    g.setColour(juce::Colour(Palette::kSilkWhite));
    g.setFont(fontSemiCondensed(23.0f).withExtraKerningFactor(0.08f));
    g.drawText("YAMAHA", 924, 52, 160, 26, juce::Justification::centred);

    // Warm champagne-gold PROGRAM CHANGE sub-header
    g.setColour(juce::Colour(Palette::kLogoGoldHi));
    g.setFont(fontCondensed(10.2f));
    g.drawText("PROGRAM CHANGE", 924, 79, 160, 14, juce::Justification::centred);

    // Keypad top alpha legends & bottom NO / YES/ENTER gold labels
    for (int i = 0; i < 12; ++i) {
        const auto b = keypadBtns_[size_t(i)]->getBounds().toFloat();
        const auto& spec = kKeypadSpecs[size_t(i)];
        if (spec.topLegend[0] != '\0') {
            g.setColour(juce::Colour(Palette::kSilkWhite).withAlpha(0.82f));
            g.setFont(fontCondensed(8.2f));
            g.drawText(spec.topLegend, int(b.getX() - 4.0f), int(b.getY() - 12.0f),
                       int(b.getWidth() + 8.0f), 11, juce::Justification::centred);
        }
        if (spec.botLegend[0] != '\0') {
            g.setColour(juce::Colour(Palette::kLogoGoldHi));
            g.setFont(fontCondensed(8.4f));
            g.drawText(spec.botLegend, int(b.getX() - 6.0f), int(b.getBottom() + 2.0f),
                       int(b.getWidth() + 12.0f), 11, juce::Justification::centred);
        }
    }

    // Subtle etched EDIT rule cleanly clear of NO / YES/ENTER legends above
    g.setColour(juce::Colour(Palette::kSilkMuted).withAlpha(0.32f));
    g.drawHorizontalLine(263, 926.0f, 984.0f);
    g.drawHorizontalLine(263, 1024.0f, 1082.0f);
    g.setColour(juce::Colour(Palette::kSilkMuted).withAlpha(0.75f));
    g.setFont(fontCondensed(7.8f));
    g.drawText("EDIT", 984, 257, 40, 11, juce::Justification::centred);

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
    g.drawText("CONTROL SYNTHESIZER", 1086, 68, 112, 12, juce::Justification::centredRight);

    g.setColour(juce::Colour(Palette::kSilkWhite).withAlpha(0.94f));
    g.setFont(fontCondensed(8.2f));
    g.drawText("ANALOG PHYSICAL MODELING", 1086, 80, 112, 11, juce::Justification::centredRight);

    // Custom vector AN1x logo: slanted hollow-outlined A & N, solid metallic champagne-gold 1 & x
    const float ox = 1203.0f;
    const float oy = 61.0f;
    const float h  = 30.0f;

    juce::ColourGradient goldGrad(juce::Colour(Palette::kLogoGoldHi), ox, oy,
                                  juce::Colour(Palette::kLogoGoldLo), ox, oy + h, false);
    goldGrad.addColour(0.45, juce::Colour(0xFFF2E0B2));

    // Hollow slanted geometric 'A'
    juce::Path letterA;
    letterA.startNewSubPath(ox + 0.0f,  oy + h);
    letterA.lineTo(ox + 14.0f, oy);
    letterA.lineTo(ox + 20.5f, oy);
    letterA.lineTo(ox + 31.0f, oy + h);
    letterA.lineTo(ox + 24.8f, oy + h);
    letterA.lineTo(ox + 21.8f, oy + h * 0.76f);
    letterA.lineTo(ox + 9.2f,  oy + h * 0.76f);
    letterA.lineTo(ox + 5.8f,  oy + h);
    letterA.closeSubPath();
    letterA.startNewSubPath(ox + 16.8f, oy + 7.4f);
    letterA.lineTo(ox + 11.8f, oy + h * 0.58f);
    letterA.lineTo(ox + 20.2f, oy + h * 0.58f);
    letterA.closeSubPath();

    // Hollow wide slanted geometric 'N'
    const float nx = ox + 34.5f;
    juce::Path letterN;
    letterN.startNewSubPath(nx + 0.0f,  oy + h);
    letterN.lineTo(nx + 5.0f,  oy);
    letterN.lineTo(nx + 11.8f, oy);
    letterN.lineTo(nx + 24.5f, oy + h - 8.5f);
    letterN.lineTo(nx + 28.0f, oy);
    letterN.lineTo(nx + 33.8f, oy);
    letterN.lineTo(nx + 28.8f, oy + h);
    letterN.lineTo(nx + 22.0f, oy + h);
    letterN.lineTo(nx + 9.2f,  oy + 8.8f);
    letterN.lineTo(nx + 5.6f,  oy + h);
    letterN.closeSubPath();

    // Solid bold slightly slanted '1' with crisp clearance before 'x'
    const float ix = ox + 71.5f;
    juce::Path digit1;
    digit1.startNewSubPath(ix + 0.5f,  oy + 5.2f);
    digit1.lineTo(ix + 7.2f,  oy);
    digit1.lineTo(ix + 12.2f, oy);
    digit1.lineTo(ix + 8.6f,  oy + h);
    digit1.lineTo(ix + 2.8f,  oy + h);
    digit1.lineTo(ix + 5.8f,  oy + 6.6f);
    digit1.lineTo(ix + 0.5f,  oy + 9.2f);
    digit1.closeSubPath();

    // Solid bold lowercase wide slanted 'x'
    const float xx = ox + 86.0f;
    const float xy = oy + 9.5f;
    const float xh = h - 9.5f;
    juce::Path letterX;
    letterX.startNewSubPath(xx + 1.2f,  xy);
    letterX.lineTo(xx + 6.8f,  xy);
    letterX.lineTo(xx + 11.2f, xy + xh * 0.36f);
    letterX.lineTo(xx + 17.5f, xy);
    letterX.lineTo(xx + 22.6f, xy);
    letterX.lineTo(xx + 14.0f, xy + xh * 0.50f);
    letterX.lineTo(xx + 20.4f, xy + xh);
    letterX.lineTo(xx + 14.6f, xy + xh);
    letterX.lineTo(xx + 10.4f, xy + xh * 0.64f);
    letterX.lineTo(xx + 4.0f,  xy + xh);
    letterX.lineTo(xx - 1.0f,  xy + xh);
    letterX.lineTo(xx + 7.4f,  xy + xh * 0.50f);
    letterX.closeSubPath();

    g.setColour(juce::Colours::black.withAlpha(0.42f));
    g.strokePath(letterA, juce::PathStrokeType(1.65f), juce::AffineTransform::translation(0.8f, 1.2f));
    g.strokePath(letterN, juce::PathStrokeType(1.65f), juce::AffineTransform::translation(0.8f, 1.2f));
    g.fillPath(digit1, juce::AffineTransform::translation(0.8f, 1.2f));
    g.fillPath(letterX, juce::AffineTransform::translation(0.8f, 1.2f));

    g.setGradientFill(goldGrad);
    g.strokePath(letterA, juce::PathStrokeType(1.55f, juce::PathStrokeType::mitered, juce::PathStrokeType::butt));
    g.strokePath(letterN, juce::PathStrokeType(1.55f, juce::PathStrokeType::mitered, juce::PathStrokeType::butt));
    g.fillPath(digit1);
    g.fillPath(letterX);
}

void An1xPanel::drawSignalSchematic(juce::Graphics& g, juce::Rectangle<float> r, int activeGroup) const {
    // Authentic Yamaha AN1x schematic diagram (CTRL bus + VCO -> MIX/VCF -> VCA -> EFFECT + FEEDBACK)
    const bool litCtrl = (activeGroup == 0 || activeGroup == 7);
    const bool litVco  = (activeGroup == 1 || activeGroup == 2 || activeGroup == 3);
    const bool litVcf  = (activeGroup == 4 || activeGroup == 5);
    const bool litVca  = (activeGroup == 6);
    const bool litFx   = (activeGroup == 6 || activeGroup == 7);

    const juce::Colour busFill = juce::Colour(0xFF5D7294);
    const juce::Colour boxFill = juce::Colour(0xFF475C7D);
    const juce::Colour subFill = juce::Colour(0xFF283C5E);
    const juce::Colour litCol  = juce::Colour(Palette::kBandTeal);

    // Top horizontal CTRL modulation bus bar
    const auto ctrlBar = juce::Rectangle<float>(r.getX(), r.getY() + 10.0f, r.getWidth(), 8.0f);
    g.setColour(litCtrl ? litCol.withAlpha(0.75f) : busFill.withAlpha(0.70f));
    g.fillRect(ctrlBar);

    g.setColour(juce::Colour(Palette::kSilkWhite).withAlpha(0.88f));
    g.setFont(fontCondensed(8.2f));
    g.drawText("CTRL", int(r.getX()), int(r.getY()), 34, 10, juce::Justification::centredLeft);

    // PEG / LFO2 / LFO1 dark modulation sub-blocks directly below CTRL bus
    const float modY = r.getY() + 21.0f;
    auto drawModTag = [&](float mx, float mw, const char* lbl) {
        g.setColour(litCtrl ? juce::Colour(0xFF153835) : juce::Colour(0xFF162033));
        g.fillRoundedRectangle(mx, modY, mw, 11.0f, 1.5f);
        g.setColour(litCtrl ? litCol : juce::Colour(Palette::kSilkWhite).withAlpha(0.78f));
        g.setFont(fontCondensed(7.6f));
        g.drawFittedText(lbl, int(mx), int(modY), int(mw), 11, juce::Justification::centred, 1);
    };
    drawModTag(r.getX() + 2.0f,  26.0f, "PEG");
    drawModTag(r.getX() + 34.0f, 28.0f, "LFO2");
    drawModTag(r.getX() + 68.0f, 82.0f, "LFO1");

    // 4 main synthesis stage boxes
    const float boxY = r.getY() + 38.0f;
    const float boxH = 66.0f;
    const juce::Rectangle<float> vcoBox(r.getX(),          boxY, 52.0f, boxH);
    const juce::Rectangle<float> vcfBox(r.getX() + 57.0f,  boxY, 54.0f, boxH);
    const juce::Rectangle<float> vcaBox(r.getX() + 116.0f, boxY, 44.0f, boxH);
    const juce::Rectangle<float> fxBox (r.getX() + 165.0f, boxY, 51.0f, boxH);

    // Vertical modulation tap stems from CTRL bus into each stage with tiny arrowheads
    g.setColour(busFill.withAlpha(0.72f));
    for (float sx : { vcoBox.getCentreX(), vcfBox.getCentreX(), vcaBox.getCentreX(), fxBox.getCentreX() }) {
        g.drawVerticalLine(int(sx), ctrlBar.getBottom(), boxY);
        g.drawLine(sx - 2.0f, boxY - 2.6f, sx, boxY, 1.0f);
        g.drawLine(sx + 2.0f, boxY - 2.6f, sx, boxY, 1.0f);
    }

    auto drawStageBox = [&](juce::Rectangle<float> b, const char* title, bool lit) {
        g.setColour(lit ? litCol.withAlpha(0.24f) : boxFill.withAlpha(0.55f));
        g.fillRoundedRectangle(b, 2.0f);
        g.setColour(lit ? litCol : juce::Colour(Palette::kSilkMuted).withAlpha(0.50f));
        g.drawRoundedRectangle(b, 2.0f, lit ? 1.25f : 0.85f);
        g.setColour(lit ? juce::Colours::white : juce::Colour(Palette::kSilkWhite).withAlpha(0.88f));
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
    drawStageBox(vcoBox, "VCO", litVco);
    drawSubCell({ vcoBox.getX() + 4.0f, vcoBox.getY() + 15.0f, 44.0f, 14.0f }, "VCO1 SYNC");
    drawSubCell({ vcoBox.getX() + 4.0f, vcoBox.getY() + 33.0f, 44.0f, 11.0f }, "FM");
    drawSubCell({ vcoBox.getX() + 4.0f, vcoBox.getY() + 48.0f, 44.0f, 13.0f }, "VCO2");

    // MIX / VCF stage
    drawStageBox(vcfBox, "MIX/VCF", litVcf);
    drawSubCell({ vcfBox.getX() + 4.0f,  vcfBox.getY() + 15.0f, 22.0f, 19.0f }, "RING");
    drawSubCell({ vcfBox.getX() + 4.0f,  vcfBox.getY() + 38.0f, 22.0f, 22.0f }, "NOISE");
    drawSubCell({ vcfBox.getX() + 29.0f, vcfBox.getY() + 15.0f, 21.0f, 24.0f }, "VCF");
    drawSubCell({ vcfBox.getX() + 29.0f, vcfBox.getY() + 43.0f, 21.0f, 17.0f }, "FEG");

    // VCA stage (with iconic triangular amp glyph)
    drawStageBox(vcaBox, "VCA", litVca);
    {
        juce::Path ampTri;
        const float tx = vcaBox.getX() + 11.0f;
        const float ty = vcaBox.getY() + 16.0f;
        ampTri.startNewSubPath(tx, ty);
        ampTri.lineTo(tx + 22.0f, ty + 11.0f);
        ampTri.lineTo(tx, ty + 22.0f);
        ampTri.closeSubPath();
        g.setColour(litVca ? litCol.withAlpha(0.85f) : juce::Colour(Palette::kSilkWhite).withAlpha(0.55f));
        g.fillPath(ampTri);
    }
    drawSubCell({ vcaBox.getX() + 7.0f, vcaBox.getY() + 43.0f, 30.0f, 17.0f }, "AEG");

    // EFFECT stage
    drawStageBox(fxBox, "EFFECT", litFx);
    drawSubCell({ fxBox.getX() + 4.0f,  fxBox.getY() + 15.0f, 20.0f, 19.0f }, "VARI");
    drawSubCell({ fxBox.getX() + 27.0f, fxBox.getY() + 15.0f, 20.0f, 19.0f }, "EQ");
    drawSubCell({ fxBox.getX() + 4.0f,  fxBox.getY() + 39.0f, 20.0f, 21.0f }, "DLY");
    drawSubCell({ fxBox.getX() + 27.0f, fxBox.getY() + 39.0f, 20.0f, 21.0f }, "REV");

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

void An1xPanel::paint(juce::Graphics& g) {
    const int activeGroup = getActiveKnobGroupIndex();
    drawMoldedBlueChassis(g);
    drawTopStudioBar(g);
    drawLeftInlayAndKnobs(g, activeGroup);
    drawDisplayBezel(g);
    drawKeypadAndPerfLegends(g);
    drawAn1xGoldEmblem(g);
    drawSignalSchematic(g, schematicRect_, activeGroup);
}

} // namespace an1xui

// -----------------------------------------------------------------------------
// OpenAN1xEditor (Aspect-Ratio-Locked Resizable VST3 / AU / Standalone Wrapper)
// -----------------------------------------------------------------------------

OpenAN1xEditor::OpenAN1xEditor(OpenAN1xProcessor& proc)
    : AudioProcessorEditor(&proc),
      processor_(proc),
      panel_(proc) {
    addAndMakeVisible(panel_);

    setResizable(true, true);
    getConstrainer()->setFixedAspectRatio(double(kWidth) / double(kHeight));
    setResizeLimits(int(std::lround(double(kWidth) * 0.65)),
                    int(std::lround(double(kHeight) * 0.65)),
                    int(std::lround(double(kWidth) * 1.50)),
                    int(std::lround(double(kHeight) * 1.50)));
    setSize(kWidth, kHeight);
    setWantsKeyboardFocus(true);

    panel_.onScaleRequest = [this](float scale) {
        setSize(int(std::lround(double(kWidth) * double(scale))),
                int(std::lround(double(kHeight) * double(scale))));
    };

    startTimerHz(30);
}

OpenAN1xEditor::~OpenAN1xEditor() {
    stopTimer();
}

void OpenAN1xEditor::paint(juce::Graphics& g) {
    g.fillAll(juce::Colour(an1xui::Palette::kChassisEdge));
    if (dragOver_) {
        g.setColour(juce::Colour(an1xui::Palette::kBandTeal).withAlpha(0.18f));
        g.fillAll();
        g.setColour(juce::Colour(an1xui::Palette::kBandTeal));
        g.drawRect(getLocalBounds().reduced(3), 3);
    }
}

void OpenAN1xEditor::resized() {
    const auto b = getLocalBounds();
    panel_.setBounds(0, 0, kWidth, kHeight);
    const float sx = float(b.getWidth()) / float(kWidth);
    const float sy = float(b.getHeight()) / float(kHeight);
    const float s  = std::min(sx, sy);
    panel_.setTransform(juce::AffineTransform::scale(s));
    panel_.setCurrentScale(s);
}

void OpenAN1xEditor::syncFromProcessor() {
    panel_.syncFromProcessor();
}

void OpenAN1xEditor::timerCallback() {
    syncFromProcessor();
}

bool OpenAN1xEditor::isInterestedInFileDrag(const juce::StringArray& files) {
    for (const auto& f : files) {
        if (juce::File(f).hasFileExtension(".bin;.zip;.rom;.syx")) return true;
    }
    return false;
}

void OpenAN1xEditor::filesDropped(const juce::StringArray& files, int, int) {
    dragOver_ = false;
    for (const auto& f : files) {
        const juce::File file(f);
        if (file.hasFileExtension(".syx")) {
            processor_.loadSysexFromFile(file);
            continue;
        }
        processor_.loadRomFromFile(file, true);
    }
    syncFromProcessor();
    repaint();
}
