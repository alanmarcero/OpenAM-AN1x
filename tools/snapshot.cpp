#include <algorithm>
/* SPDX-License-Identifier: MPL-2.0 */
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "hw/AN1xBoard.h"
#include "suite/MidiOutFramer.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <thread>

static int gFails = 0;
static void check(bool ok, const char* msg) {
    std::printf("  [%s] %s\n", ok ? " OK " : "FAIL", msg);
    if (!ok) ++gFails;
}

static OpenAN1xProcessor::UiSnapshot makeDemoSnapshot() {
    OpenAN1xProcessor::UiSnapshot s;
    s.romLoaded        = true;
    s.dualVop3         = true;
    s.displayOn        = true;
    s.lcdText          = "MajorBrass  004";
    s.currentVoice     = 3;
    s.currentVoiceName = "MajorBrass";
    s.romFilename      = "AN1x-1.04.BIN";
    s.ledScene1        = true;
    s.ledScene2        = false;
    s.ledKnobGroup[5]  = true; // VCF active (authentic seafoam-teal group)
    s.peakL            = 0.62f;
    s.peakR            = 0.58f;
    s.voiceLevels      = { 0.88f, 0.82f, 0.76f, 0.70f, 0.64f, 0.84f, 0.74f, 0.0f, 0.0f, 0.0f };
    for (int i = 0; i < openan1x::AN1xBoard::kScopeSize; ++i) {
        const float ph = float(i) * 0.145f;
        const float wave = 0.55f * std::sin(ph)
                         + 0.28f * std::sin(2.0f * ph + 0.35f)
                         + 0.14f * std::sin(3.0f * ph + 0.70f)
                         + 0.08f * std::sin(5.0f * ph);
        s.scope[size_t(i)] = std::clamp(wave * 0.78f, -0.95f, 0.95f);
    }
    s.variType = 1;  // CHORUS 1
    s.variWet  = 66; // 52%
    s.delayLvl = 6;
    s.revLvl   = 18;
    return s;
}

static std::vector<uint8_t> makeSynthRom() {
    std::vector<uint8_t> synthRom(openan1x::AN1xBoard::kRomSize, 0x00);
    // Valid big-endian H8/3002 reset vector -> 0x000100, where opcode 0x0180 (SLEEP) idles cleanly
    synthRom[0] = 0x00; synthRom[1] = 0x00; synthRom[2] = 0x01; synthRom[3] = 0x00;
    synthRom[0x100] = 0x01; synthRom[0x101] = 0x80;
    std::memcpy(synthRom.data() + openan1x::AN1xBoard::kFactoryVoicesRomOffset, "TestFact01", 10);
    return synthRom;
}

static void verifyHardwareAndUiContracts(OpenAN1xProcessor& proc, OpenAN1xEditor& ed) {
    // 1. Hardware 6-position wafer switch latching, reset clearing & active-low readback at 0x680000
    {
        openan1x::AN1xBoard board;
        static constexpr uint8_t kExpectedMask[6] = {
            uint8_t(~(1u << 3)), uint8_t(~(1u << 4)), uint8_t(~(1u << 5)),
            uint8_t(~(1u << 6)), uint8_t(~(1u << 7)), uint8_t(~(1u << 2))
        };
        bool rotaOk = (board.getRotaryPosition() == -1);
        board.onPortWrite(0xCB, 7, 0); // Select switch matrix column 7
        for (int pos = 0; pos < 6; ++pos) {
            board.setRotaryPosition(pos);
            if (board.getRotaryPosition() != pos || board.read8(0x680000u) != kExpectedMask[pos]) {
                rotaOk = false;
            }
        }
        board.reset(true);
        if (board.getRotaryPosition() != -1) rotaOk = false;
        check(rotaOk, "AN1xBoard::setRotaryPosition latches Rota1..Rota6 and reset() clears switch matrix");

        // Simultaneous Scene 1 + Scene 2 (CTRL morph) sets both col 1 bit 3 & bit 2 simultaneously
        board.clearAllSwitches();
        board.onPortWrite(0xCB, 1, 0);
        board.setPanelSwitch(openan1x::AN1xBoard::SwitchId::Scene1, true);
        board.setPanelSwitch(openan1x::AN1xBoard::SwitchId::Scene2, true);
        const bool bothHeld = (board.read8(0x680000u) == uint8_t(~((1u << 3) | (1u << 2))));
        board.setPanelSwitch(openan1x::AN1xBoard::SwitchId::Scene1, false);
        board.setPanelSwitch(openan1x::AN1xBoard::SwitchId::Scene2, false);
        const bool bothRel = (board.read8(0x680000u) == 0xFFu);
        check(bothHeld && bothRel, "Simultaneous Scene 1 + Scene 2 (CTRL morph) switch matrix state verified");

        // Switches 1-5 use bit 4 for UP and bit 6 for DOWN. Switches 6-10 use bits 5 and 7.
        static constexpr uint8_t kParamCol[10] = { 1, 6, 2, 4, 0, 1, 6, 2, 4, 0 };
        bool paramOk = true;
        for (int i = 0; i < 10; ++i) {
            for (const bool up : { true, false }) {
                const auto first = up ? openan1x::AN1xBoard::SwitchId::ParamUp1 : openan1x::AN1xBoard::SwitchId::ParamDown1;
                const auto sw = openan1x::AN1xBoard::SwitchId(int(first) + i);
                const int bit = (i < 5 ? 4 : 5) + (up ? 0 : 2);
                board.onPortWrite(0xCB, kParamCol[i], 0);
                board.setPanelSwitch(sw, true);
                paramOk = paramOk && board.read8(0x680000u) == uint8_t(~(1u << bit));
                board.setPanelSwitch(sw, false);
                paramOk = paramOk && board.read8(0x680000u) == 0xFFu;
            }
        }
        check(paramOk, "Parameter UP/DOWN switches 1-10 close their own switch matrix contacts");
    }

    // 2. LCD 10+5 row splitting preserves exact firmware DDRAM leading whitespace
    {
        const auto [r1a, r2a] = an1xui::AN1xLcdView::splitLcdRows("MajorBrass  004");
        const auto [r1b, r2b] = an1xui::AN1xLcdView::splitLcdRows("Welcome to AN1x");
        const auto [r1c, r2c] = an1xui::AN1xLcdView::splitLcdRows("Cutoff      +12");
        const auto [r1d, r2d] = an1xui::AN1xLcdView::splitLcdRows("Test Mode V1.04");
        check(r1a == "MajorBrass" && r2a == "  004" &&
              r1b == "Welcome to" && r2b == " AN1x" &&
              r1c == "Cutoff    " && r2c == "  +12" &&
              r1d == "Test Mode " && r2d == "V1.04",
              "AN1xLcdView::splitLcdRows preserves exact 10+5 DDRAM column spacing");

        openan1x::AN1xLcd lcd;
        auto write = [&lcd](bool rs, uint8_t v) {
            lcd.onPortWrite(0xD3, uint8_t(v & 0x3Du));
            lcd.onPortWrite(0xD6, uint8_t((v & 0xC2u) | (rs ? 0x04u : 0x00u)));
            lcd.onPortWrite(0xD2, 0x20);
            lcd.onPortWrite(0xD2, 0x00);
        };
        write(false, 0xC0); // DDRAM 0x40 is LCD character 10
        write(true, 0x00);
        write(true, 0x04);
        const auto text = lcd.getText();
        check(text.size() == 15 && text[10] == '\x08' && text[11] == '\x0C',
              "CGRAM glyph codes 0 and 4 reach the LCD text as 0x08 and 0x0C");
    }

    // 3. Destructor safety: no stuck switches, spring-return pitch wheel, or ribbon on teardown
    {
        bool btnReleased = false;
        {
            an1xui::An1xButton btn("TEST", an1xui::An1xButton::Style::PerfPill);
            btn.setBounds(0, 0, 40, 20);
            btn.onStateChange = [&](bool down) { if (!down) btnReleased = true; };
            btn.mouseDown(juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(),
                                           { 10.0f, 10.0f }, {}, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                           &btn, &btn, juce::Time::getCurrentTime(), { 10.0f, 10.0f },
                                           juce::Time::getCurrentTime(), 1, false));
        }
        bool wheelReset = false;
        {
            an1xui::WheelControl pw("PITCH", true);
            pw.onChange = [&](float v) { if (std::fabs(v) < 1e-4f) wheelReset = true; };
            pw.setValue(0.85f, false);
        }
        bool ribbonReleased = false;
        {
            an1xui::RibbonControl rib;
            rib.setBounds(0, 0, 140, 44);
            rib.onTouch = [&](float, float, bool touched) { if (!touched) ribbonReleased = true; };
            rib.mouseDown(juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(),
                                           { 70.0f, 12.0f }, {}, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                           &rib, &rib, juce::Time::getCurrentTime(), { 70.0f, 12.0f },
                                           juce::Time::getCurrentTime(), 1, false));
        }
        check(btnReleased && wheelReset && ribbonReleased,
              "An1xButton, WheelControl, and RibbonControl destructors prevent stuck controls");
    }

    // 4. lastMovedKnob_ preserved across APVTS attachment init + interactive schematic stages hit-test cleanly
    {
        check(ed.panel().getLastMovedKnob() == 4,
              "Editor preserves default lastMovedKnob_ (VCF Cutoff) across SliderAttachment init");
        if (proc.getUiSnapshot().romLoaded) {
            juce::String patchBtnText;
            std::function<void(juce::Component&)> findPatchBtn = [&](juce::Component& c) {
                for (int i = 0; i < c.getNumChildComponents() && patchBtnText.isEmpty(); ++i) {
                    auto* ch = c.getChildComponent(i);
                    if (auto* tb = dynamic_cast<juce::TextButton*>(ch); tb != nullptr && tb->getButtonText().endsWith("  v"))
                        patchBtnText = tb->getButtonText();
                    else if (ch != nullptr)
                        findPatchBtn(*ch);
                }
            };
            findPatchBtn(ed);
            check(patchBtnText == proc.getProgramName(proc.getCurrentProgram()) + "  v",
                  "SuiteToolbar displays active patch immediately on editor construction (before timer)");
        }
        const auto sr = ed.panel().getSchematicRect();
        const bool stagesOk =
            ed.panel().hitTestSchematicStage({ sr.getX() + 20.0f,  sr.getY() + 14.0f }) == 0 &&
            ed.panel().hitTestSchematicStage({ sr.getX() + 24.0f,  sr.getY() + 60.0f }) == 1 &&
            ed.panel().hitTestSchematicStage({ sr.getX() + 80.0f,  sr.getY() + 60.0f }) == 2 &&
            ed.panel().hitTestSchematicStage({ sr.getX() + 135.0f, sr.getY() + 60.0f }) == 3 &&
            ed.panel().hitTestSchematicStage({ sr.getX() + 190.0f, sr.getY() + 60.0f }) == 4;
        check(stagesOk, "Interactive signal-flow schematic hit-tests all 5 stages (CTRL/VCO/VCF/VCA/FX)");
    }

    // 5. File drag-over overlay renders visibly ON TOP of panel_ via paintOverChildren
    {
        auto renderCenterPixel = [&]() -> juce::Colour {
            juce::Image im(juce::Image::ARGB, OpenAN1xEditor::kWidth, OpenAN1xEditor::kHeight, true);
            {
                juce::Graphics g(im);
                ed.paintEntireComponent(g, false);
            }
            return im.getPixelAt(OpenAN1xEditor::kWidth / 2, OpenAN1xEditor::kHeight / 2);
        };
        const auto normalPx = renderCenterPixel();
        ed.fileDragEnter({ "AN1x-1.04.BIN" }, 100, 100);
        const auto dragPx = renderCenterPixel();
        ed.fileDragExit({ "AN1x-1.04.BIN" });
        const auto afterPx = renderCenterPixel();
        check(dragPx != normalPx && afterPx == normalPx,
              "File drag-over overlay renders visibly over child panel (paintOverChildren)");
    }

    // 6. Standby MDSP strip hover label matches actual click action (LOAD ROM vs BYPASS/ENABLE)
    {
        const bool labelsOk =
            an1xui::An1xPanel::getMdspRightLabel(false, true,  false) == "YSS233 MDSP  |  44.1 kHz" &&
            an1xui::An1xPanel::getMdspRightLabel(false, false, false) == "YSS233 MDSP  |  44.1 kHz" &&
            an1xui::An1xPanel::getMdspRightLabel(false, true,  true)  == "CLICK TO LOAD ROM" &&
            an1xui::An1xPanel::getMdspRightLabel(false, false, true)  == "CLICK TO LOAD ROM" &&
            an1xui::An1xPanel::getMdspRightLabel(true,  true,  true)  == "CLICK TO BYPASS" &&
            an1xui::An1xPanel::getMdspRightLabel(true,  false, true)  == "CLICK TO ENABLE";
        check(labelsOk, "MDSP strip hover prompt shows CLICK TO LOAD ROM in standby and BYPASS/ENABLE when loaded");
    }

    // 7. editRotaryPos_ clamps bounds and resets cleanly across state restore
    {
        juce::MemoryBlock saved;
        proc.getStateInformation(saved);
        proc.setEditRotaryPosition(-5);
        const bool clampedLo = (proc.getUiSnapshot().editRotaryPos == 0);
        proc.setEditRotaryPosition(99);
        const bool clampedHi = (proc.getUiSnapshot().editRotaryPos == 5);
        proc.setEditRotaryPosition(4);
        const bool setOk = (proc.getUiSnapshot().editRotaryPos == 4);
        proc.setStateInformation(saved.getData(), int(saved.getSize()));
        const bool resetOk = (proc.getUiSnapshot().editRotaryPos == 0);
        check(clampedLo && clampedHi && setOk && resetOk,
              "editRotaryPos_ clamps to 0..5 and resets cleanly on setStateInformation");

        // Regression: lockMasterSection preserves master volume & limiter across setStateInformation()
        auto lockExt = proc.getExtendedSettings();
        lockExt.rt.lockMasterSection = true;
        lockExt.rt.masterVolumeDb = -4.5f;
        lockExt.rt.limiterMode = 2;
        proc.applyExtendedSettings(lockExt);
        if (auto* mp = proc.apvts.getParameter("master_volume"))
            mp->setValueNotifyingHost(0.36f);
        proc.setStateInformation(saved.getData(), int(saved.getSize()));
        const auto afterExt = proc.getExtendedSettings();
        const float lockedMaster = proc.apvts.getParameter("master_volume") != nullptr
                                       ? proc.apvts.getParameter("master_volume")->getValue()
                                       : 0.0f;
        check(afterExt.rt.lockMasterSection
                  && std::fabs(afterExt.rt.masterVolumeDb - (-4.5f)) < 0.01f
                  && afterExt.rt.limiterMode == 2
                  && std::fabs(lockedMaster - 0.36f) < 0.01f,
              "lockMasterSection preserves master volume & limiter across setStateInformation()");

        // Regression: pastePatchFromClipboard preserves locked master_volume & locked parameters
        if (auto* mp = proc.apvts.getParameter("master_volume")) mp->setValueNotifyingHost(0.90f);
        proc.copyPatchToClipboard();
        if (auto* mp = proc.apvts.getParameter("master_volume")) mp->setValueNotifyingHost(0.28f);
        if (auto* kp = proc.apvts.getParameter("knob_1")) kp->setValueNotifyingHost(0.77f);
        proc.midiCc().setLocked("knob_1", true);
        proc.pastePatchFromClipboard();
        const float pasteMaster = proc.apvts.getParameter("master_volume") != nullptr
                                      ? proc.apvts.getParameter("master_volume")->getValue()
                                      : 0.0f;
        const float pasteKnob1 = proc.apvts.getParameter("knob_1") != nullptr
                                     ? proc.apvts.getParameter("knob_1")->getValue()
                                     : 0.0f;
        check(std::fabs(pasteMaster - 0.28f) < 0.01f && std::fabs(pasteKnob1 - 0.77f) < 0.01f,
              "pastePatchFromClipboard preserves locked master_volume and locked parameters");
        proc.midiCc().setLocked("knob_1", false);

        // Regression: sendAllNotesOff() uses keyboardState.reset() so next block does not inject stale NoteOff
        proc.keyboardState.noteOn(1, 60, 0.85f);
        proc.sendAllNotesOff();
        juce::MidiBuffer postPanicMidi;
        postPanicMidi.addEvent(juce::MidiMessage::noteOn(1, 60, juce::uint8(100)), 0);
        proc.keyboardState.processNextMidiBuffer(postPanicMidi, 0, 128, true);
        bool hadStaleNoteOff = false;
        for (const auto meta : postPanicMidi)
            if (meta.getMessage().isNoteOff()) hadStaleNoteOff = true;
        check(!hadStaleNoteOff, "sendAllNotesOff() does not inject stale MidiKeyboardState NoteOff on next block");

        lockExt.rt.lockMasterSection = false;
        proc.applyExtendedSettings(lockExt);
        proc.setStateInformation(saved.getData(), int(saved.getSize()));
    }

    // 8. Teardown safety while a hardware switch button inside An1xPanel is held pressed
    {
        auto tempEd = std::unique_ptr<OpenAN1xEditor>(static_cast<OpenAN1xEditor*>(proc.createEditor()));
        auto* btn = dynamic_cast<an1xui::An1xButton*>(tempEd->panel().getComponentAt(75, 280));
        const bool foundBtn = (btn != nullptr);
        if (foundBtn) {
            btn->mouseDown(juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(),
                                            { 10.0f, 8.0f }, {}, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                            btn, btn, juce::Time::getCurrentTime(), { 10.0f, 8.0f },
                                            juce::Time::getCurrentTime(), 1, false));
        }
        tempEd.reset(); // Must not dereference already-destroyed sibling components during teardown
        check(foundBtn, "OpenAN1xEditor destroys safely while a front-panel switch button is held down");
    }

    // 9. Clicking schematic EFFECT stage toggles fx_enabled via shared APVTS helper
    {
        const bool before = proc.apvts.getRawParameterValue("fx_enabled")->load() > 0.5f;
        const auto sr = ed.panel().getSchematicRect();
        const juce::Point<float> fxPt(sr.getX() + 190.0f, sr.getY() + 60.0f);
        ed.panel().mouseDown(juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(),
                                              fxPt, {}, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                              &ed.panel(), &ed.panel(), juce::Time::getCurrentTime(), fxPt,
                                              juce::Time::getCurrentTime(), 1, false));
        const bool toggled = (proc.apvts.getRawParameterValue("fx_enabled")->load() > 0.5f) != before;
        ed.panel().mouseDown(juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(),
                                              fxPt, {}, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                              &ed.panel(), &ed.panel(), juce::Time::getCurrentTime(), fxPt,
                                              juce::Time::getCurrentTime(), 1, false));
        const bool restored = (proc.apvts.getRawParameterValue("fx_enabled")->load() > 0.5f) == before;
        check(toggled && restored, "Schematic EFFECT click toggles fx_enabled cleanly via shared helper");

        auto* modals = juce::ModalComponentManager::getInstance();
        bool kept = true;
        bool menus = true;
        for (const auto pos : { ed.panel().getMdspStripRect().getCentre(), fxPt }) {
            for (const int mods : { int(juce::ModifierKeys::rightButtonModifier),
                                    juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::altModifier }) {
                const float fxBefore = proc.apvts.getRawParameterValue("fx_enabled")->load();
                const int modalsBefore = modals->getNumModalComponents();
                ed.panel().mouseDown(juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(),
                                                      pos, juce::ModifierKeys(mods), 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                                      &ed.panel(), &ed.panel(), juce::Time::getCurrentTime(), pos,
                                                      juce::Time::getCurrentTime(), 1, false));
                kept = kept && proc.apvts.getRawParameterValue("fx_enabled")->load() == fxBefore;
                menus = menus && modals->getNumModalComponents() > modalsBefore;
                juce::PopupMenu::dismissAllActiveMenus();
            }
        }
        check(kept && menus, "Right-click and Alt-click on the MDSP strip and EFFECT box open the FX menu and keep fx_enabled");
    }

    // 9b. Right-click and Alt-click on switches, the mod wheel and the ribbon open the menu and keep the value
    {
        auto menuClick = [](juce::Component& c, juce::ModifierKeys mods) {
            const juce::Point<float> down(c.getWidth() * 0.8f, c.getHeight() * 0.5f);
            const juce::Point<float> up(c.getWidth() * 0.3f, c.getHeight() * 0.2f);
            const auto now = juce::Time::getCurrentTime();
            auto event = [&](juce::Point<float> pos) {
                return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), pos, mods,
                                        0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, now, down, now, 1, false);
            };
            c.mouseDown(event(down));
            c.mouseDrag(event(up));
            c.mouseUp(event(up));
        };
        const juce::ModifierKeys rightClick(juce::ModifierKeys::rightButtonModifier);
        const juce::ModifierKeys altClick(juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::altModifier);
        static constexpr std::pair<const char*, const char*> kTooltipToParam[] = {
            { "Toggle YSS233", "fx_enabled" },
            { "Toggle the Analog Unison", "openam_unison_on" },
            { "Unison Circuit Model", "openam_unison_model" },
            { "Modulation Wheel", "mod_wheel" },
        };
        bool allKept = true;
        int controls = 0;
        for (auto* child : ed.panel().getChildren()) {
            const char* paramId = dynamic_cast<an1xui::RibbonControl*>(child) != nullptr ? "ribbon_x" : nullptr;
            if (auto* tip = dynamic_cast<juce::SettableTooltipClient*>(child)) {
                const auto* match = std::find_if(std::begin(kTooltipToParam), std::end(kTooltipToParam),
                                                 [tip](const auto& m) { return tip->getTooltip().startsWith(m.first); });
                if (match != std::end(kTooltipToParam)) paramId = match->second;
            }
            if (paramId == nullptr) continue;
            ++controls;
            for (const auto mods : { rightClick, altClick }) {
                const float before = proc.apvts.getRawParameterValue(paramId)->load();
                menuClick(*child, mods);
                allKept = allKept && proc.apvts.getRawParameterValue(paramId)->load() == before;
            }
        }
        juce::PopupMenu::dismissAllActiveMenus();
        check(controls == 5 && allKept, "Right-click and Alt-click keep FX, UNISON, ANALOG, mod wheel and ribbon values");

        int switches = 0;
        int calls = 0;
        for (auto* child : ed.panel().getChildren()) {
            auto* btn = dynamic_cast<an1xui::An1xButton*>(child);
            if (btn == nullptr || !(btn->getTooltip().startsWith("Store Voice") || btn->getTooltip().startsWith("Boot AN1x")))
                continue;
            ++switches;
            const auto onStateChange = btn->onStateChange;
            const auto onClick = btn->onClick;
            btn->onStateChange = [&calls](bool) { ++calls; };
            btn->onClick = [&calls] { ++calls; };
            for (const auto mods : { rightClick, altClick }) menuClick(*btn, mods);
            btn->onStateChange = onStateChange;
            btn->onClick = onClick;
        }
        check(switches == 2 && calls == 0, "Right-click and Alt-click on STORE and TEST do nothing");

        juce::StringArray tooltips;
        std::function<void(juce::Component&)> collect = [&](juce::Component& c) {
            if (auto* tip = dynamic_cast<juce::SettableTooltipClient*>(&c)) tooltips.add(tip->getTooltip());
            for (auto* child : c.getChildren()) collect(*child);
        };
        collect(ed);
        const auto allTips = tooltips.joinIntoString("\n");
        check(allTips.contains("Single, Unison, Dual, Dual Unison, Split or Split Unison")
                  && allTips.contains("AN1x Visual Editor") && !allTips.contains("Post-FX Rack")
                  && !allTips.contains("silicon") && !allTips.contains("Zero-Allocation"),
              "Tooltips list the LAYER modes and name the FX editor, with no silicon or Zero-Allocation claims");
    }

    // 9c. Right-click and Alt-click on panel knobs open the menu and keep the value
    {
        int sliders = 0;
        bool allKept = true;
        for (auto* child : ed.panel().getChildren()) {
            auto* slider = dynamic_cast<juce::Slider*>(child);
            if (slider == nullptr) continue;
            ++sliders;
            for (const int mods : { int(juce::ModifierKeys::rightButtonModifier),
                                    juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::altModifier }) {
                slider->setValue(slider->proportionOfLengthToValue(0.3), juce::sendNotificationSync);
                const double before = slider->getValue();
                const juce::Point<float> down(slider->getWidth() * 0.5f, slider->getHeight() * 0.5f);
                const juce::Point<float> up = down.translated(20.0f, -20.0f);
                const auto now = juce::Time::getCurrentTime();
                auto event = [&](juce::Point<float> pos) {
                    return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), pos, juce::ModifierKeys(mods),
                                            0.0f, 0.0f, 0.0f, 0.0f, 0.0f, slider, slider, now, down, now, 1, false);
                };
                slider->mouseDown(event(down));
                slider->mouseDrag(event(up));
                slider->mouseUp(event(up));
                allKept = allKept && std::abs(slider->getValue() - before) < 1e-6;
            }
        }
        check(sliders >= 12 && allKept, "Right-click and Alt-click keep the master, control and unison knob values");
    }

    // 9d. SoftClip passes signals below its knee unchanged
    {
        suite::SafetyLimiter softClip;
        softClip.prepare(48000.0);
        softClip.setMode(suite::SafetyLimiter::Mode::SoftClip);
        float maxDiff = 0.0f;
        float maxLoud = 0.0f;
        for (const float amp : { 0.5012f, 1.9953f }) { // -6 and +6 dBFS
            std::vector<float> sine(4800);
            for (size_t i = 0; i < sine.size(); ++i)
                sine[i] = amp * float(std::sin(2.0 * juce::MathConstants<double>::pi * 1000.0 * double(i) / 48000.0));
            auto out = sine;
            softClip.process(out.data(), out.data(), int(out.size()));
            for (size_t i = 0; i < out.size(); ++i) {
                if (amp < 1.0f) maxDiff = std::max(maxDiff, std::fabs(out[i] - sine[i]));
                else maxLoud = std::max(maxLoud, std::fabs(out[i]));
            }
        }
        std::printf("SoftClip: -6 dBFS max change %.6f, +6 dBFS peak %.6f\n", maxDiff, maxLoud);
        check(maxDiff == 0.0f && maxLoud <= std::pow(10.0f, -0.3f / 20.0f) + 1.0e-6f,
              "SoftClip is transparent at -6 dBFS and stays at the ceiling at +6 dBFS");
    }

    // 9e. A state restore sets a bool parameter that holds a raw host value to exactly on
    {
        auto* fx = proc.apvts.getParameter("fx_enabled");
        const float fxBefore = fx->getValue();
        fx->setValueNotifyingHost(1.0f);
        juce::MemoryBlock saved;
        proc.getStateInformation(saved);
        fx->setValueNotifyingHost(0.6f);
        proc.setStateInformation(saved.getData(), int(saved.getSize()));
        std::printf("fx_enabled after restore: %.4f\n", fx->getValue());
        check(fx->getValue() == 1.0f, "State restore snaps a raw 0.6 bool value to exactly on");
        fx->setValueNotifyingHost(fxBefore);
    }

    // 9f. Extended Settings shows no control for a setting that the plugin never reads
    {
        ed.setSettingsOverlayVisible(true);
        juce::StringArray texts;
        std::function<void(juce::Component&)> collect = [&](juce::Component& c) {
            if (auto* label = dynamic_cast<juce::Label*>(&c)) texts.add(label->getText());
            if (auto* button = dynamic_cast<juce::Button*>(&c)) texts.add(button->getButtonText());
            if (auto* tabs = dynamic_cast<juce::TabbedComponent*>(&c)) {
                texts.addArray(tabs->getTabNames());
                for (int i = 0; i < tabs->getNumTabs(); ++i) collect(*tabs->getTabContentComponent(i));
            }
            for (auto* child : c.getChildren()) collect(*child);
        };
        for (auto* child : ed.getChildren())
            if (auto* dialog = dynamic_cast<suite::ExtendedSettingsDialog*>(child)) collect(*dialog);
        ed.setSettingsOverlayVisible(false);
        const juce::StringArray unread{ "Realtime Quality:", "Offline Render Quality:", "HW Safety Buffer:",
            "Turbo MIDI (vs Authentic 31.25 kbps UART)", "CPU Multicore Processing", "OpenGL UI Acceleration (restart editor)",
            "Pitch Bend Override:", "Enable MPE (Per-Note Bend / Slide CC74 / Pressure)", "Assignable Macros (1-8):",
            "Master A4 (Hz):", "Fine Tune (cents):", "Polyphony Limit (0=Def):", "Vintage Drift:", "Stereo Voice Spread:",
            "Voice Steal Priority:", "Mono Note Priority:", "Authentic Hardware DAC Character", "Load Scala (.scl)...",
            "Show Tooltips", "Show On-Screen Keyboard", "Post-FX" };
        juce::StringArray shown;
        for (const auto& t : unread)
            if (texts.contains(t)) shown.add(t);
        std::printf("Extended Settings unread controls shown: %d (%s)\n", shown.size(), shown.joinIntoString(", ").toRawUTF8());
        check(shown.isEmpty() && texts.contains("Velocity Curve:"),
              "Extended Settings hides every control whose setting the plugin never reads");
    }

    // 9g. Validators, test hosts, and Python wrappers stay out of the last-session file
    {
        check(suite::LastSessionState::isPluginHelperProcessName("auvaltool")
                  && suite::LastSessionState::isPluginHelperProcessName("pluginval")
                  && suite::LastSessionState::isPluginHelperProcessName("vst3plugintesthost")
                  && suite::LastSessionState::isPluginHelperProcessName("python")
                  && suite::LastSessionState::isPluginHelperProcessName("python3")
                  && suite::LastSessionState::isPluginHelperProcessName("python3.12")
                  && suite::LastSessionState::isPluginHelperProcessName("pythonw")
                  && !suite::LastSessionState::isPluginHelperProcessName("reaper"),
              "Validators, test hosts, and Python processes do not write the last-session file");
    }

    // 9j. Crash recovery checks the settings file that the Standalone app writes
#if JUCE_MAC
    {
        suite::LastSessionState settingsProbe(proc, "OpenAM-AN1x");
        check(settingsProbe.standaloneSettingsFile() == juce::File("~/Library/Application Support/OpenAM-AN1x.settings"),
              "Crash recovery checks the settings file the Standalone writes");
    }
#endif

    // 9h. The LIM button is lit only while the limiter is on
    {
        std::function<juce::TextButton*(juce::Component&)> findLim = [&](juce::Component& c) -> juce::TextButton* {
            if (auto* b = dynamic_cast<juce::TextButton*>(&c); b != nullptr && b->getTitle() == "Safety Limiter") return b;
            for (auto* child : c.getChildren())
                if (auto* found = findLim(*child)) return found;
            return nullptr;
        };
        auto* lim = findLim(ed);
        bool litOnlyWhenOn = lim != nullptr;
        for (int i = 0; litOnlyWhenOn && i < 4; ++i) { // four clicks cycle back to the starting mode
            const auto colourBefore = lim->findColour(juce::TextButton::buttonColourId);
            const bool wasOff = lim->getButtonText() == "LIM:-";
            lim->onClick();
            const bool isOff = lim->getButtonText() == "LIM:-";
            litOnlyWhenOn = (lim->findColour(juce::TextButton::buttonColourId) != colourBefore) == (wasOff != isOff);
        }
        check(litOnlyWhenOn, "LIM button colour changes exactly when a click turns the limiter on or off");
    }

    // 9i. The ANALOG menu offers Lock, CC Assignment and Value
    {
        std::function<void(juce::Component&, juce::StringArray&)> addTitles = [&](juce::Component& c, juce::StringArray& titles) {
            if (auto* handler = c.getAccessibilityHandler()) titles.add(handler->getTitle());
            for (auto* child : c.getChildren()) addTitles(*child, titles);
        };
        juce::StringArray titles;
        for (auto* child : ed.panel().getChildren()) {
            auto* tip = dynamic_cast<juce::SettableTooltipClient*>(child);
            if (tip == nullptr || !tip->getTooltip().startsWith("Unison Circuit Model")) continue;
            const auto now = juce::Time::getCurrentTime();
            child->mouseDown(juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), {},
                                              juce::ModifierKeys(juce::ModifierKeys::rightButtonModifier), 0.0f, 0.0f, 0.0f,
                                              0.0f, 0.0f, child, child, now, {}, now, 1, false));
            for (int i = 0; i < juce::Desktop::getInstance().getNumComponents(); ++i)
                addTitles(*juce::Desktop::getInstance().getComponent(i), titles);
        }
        juce::PopupMenu::dismissAllActiveMenus();
        std::printf("ANALOG menu items: %s\n", titles.joinIntoString(" | ").toRawUTF8());
        check(titles.contains("Lock / MIDI CC..."), "The ANALOG menu offers Lock / MIDI CC...");
    }

    // 10. ROM-loaded editRotaryPos_ synchronization across loadRomFromFile, factoryReset, diagMode, and setStateInformation
    {
        const auto synthRom = makeSynthRom();
        const juce::File tmpRom = juce::File::createTempFile(".an1x_test.bin");
        const bool wroteRom = tmpRom.replaceWithData(synthRom.data(), synthRom.size());
        bool romResetFlowOk = false;
        if (wroteRom) {
            OpenAN1xProcessor romProc;
            const bool loaded = romProc.loadRomFromFile(tmpRom, false);
            const auto& seededBanks = romProc.patchManager().banks();
            const bool seededOk = loaded
                && romProc.getCurrentProgram() == 0
                && romProc.getProgramName(0) == "001 BA AlwMini"
                && romProc.getProgramName(127) == "128 LD Saw 4 Y"
                && romProc.getUiSnapshot().currentVoiceName == "BA AlwMini"
                && seededBanks.size() >= 3
                && seededBanks[0].id == "alan_m_bank_a"
                && seededBanks[1].id == "rom_factory"
                && seededBanks[1].name == "AN1x Factory ROM (128 Voices)"
                && seededBanks[1].kind == suite::BankKind::HardwareRom
                && seededBanks[1].readOnly
                && seededBanks[1].patches.size() == 128
                && seededBanks[1].patches.front().name == "001 TestFact01"
                && seededBanks[2].id == "sram_voices"
                && seededBanks[2].patches.size() == 128
                && seededBanks[2].patches.front().name == "001 BA AlwMini"
                && !romProc.renameUserPatchBank("rom_factory", "Renamed")
                && !romProc.deleteUserPatchBank("rom_factory")
                && !romProc.duplicateUserPatchBank("rom_factory");
            check(seededOk,
                  "loadRomFromFile seeds Alan M Bank A into SRAM and exposes read-only 'rom_factory' behind it");

            {
                OpenAN1xEditor romEd(romProc);
                an1xui::An1xButton* factoryBtn = nullptr;
                for (auto* child : romEd.panel().getChildren())
                    if (auto* b = dynamic_cast<an1xui::An1xButton*>(child); b != nullptr && b->getTooltip().startsWith("Restore all 128"))
                        factoryBtn = b;
                auto click = [factoryBtn](int mods) {
                    const juce::Point<float> pos(10.0f, 10.0f);
                    const auto now = juce::Time::getCurrentTime();
                    const juce::MouseEvent e(juce::Desktop::getInstance().getMainMouseSource(), pos, juce::ModifierKeys(mods),
                                             0.0f, 0.0f, 0.0f, 0.0f, 0.0f, factoryBtn, factoryBtn, now, pos, now, 1, false);
                    factoryBtn->mouseDown(e);
                    factoryBtn->mouseUp(e);
                };
                auto* modals = juce::ModalComponentManager::getInstance();
                auto pump = [] { for (int i = 0; i < 4; ++i) juce::MessageManager::getInstance()->runDispatchLoopUntil(50); };
                bool asked = false;
                bool kept = false;
                bool restored = false;
                if (factoryBtn != nullptr) {
                    pump();
                    const int modalsBefore = modals->getNumModalComponents();
                    click(juce::ModifierKeys::rightButtonModifier);
                    click(juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::altModifier);
                    click(juce::ModifierKeys::leftButtonModifier);
                    pump();
                    asked = modals->getNumModalComponents() == modalsBefore + 1;
                    modals->cancelAllModalComponents();
                    pump();
                    kept = romProc.getProgramName(0) == "001 BA AlwMini";
                    click(juce::ModifierKeys::leftButtonModifier);
                    pump();
                    if (auto* alert = modals->getModalComponent(0)) alert->exitModalState(1);
                    pump();
                    restored = romProc.getProgramName(0) == "001 TestFact01";
                }
                check(asked && kept && restored,
                      "FACTORY asks before the reset: Restore resets SRAM; Cancel, right-click and Alt-click keep it");
            }

            romProc.setEditRotaryPosition(4);
            const bool latched4 = (romProc.getUiSnapshot().editRotaryPos == 4);

            romProc.triggerFactoryReset();
            const bool resetAfterFactory = (romProc.getUiSnapshot().editRotaryPos == 0);
            const auto& factBanks = romProc.patchManager().banks();
            const bool factoryOk = romProc.getProgramName(0) == "001 TestFact01"
                && romProc.getUiSnapshot().currentVoiceName == "TestFact01"
                && factBanks.size() >= 3
                && factBanks[0].id == "alan_m_bank_a"
                && factBanks[2].id == "sram_voices"
                && factBanks[2].patches.front().name == "001 TestFact01";
            check(factoryOk, "triggerFactoryReset restores factory SRAM and refreshes sram_voices");

            romProc.setEditRotaryPosition(3);
            const bool latched3 = (romProc.getUiSnapshot().editRotaryPos == 3);
            romProc.triggerDiagnosticMode();
            const bool resetAfterDiag = (romProc.getUiSnapshot().editRotaryPos == 0);

            juce::MemoryBlock savedRomState;
            romProc.getStateInformation(savedRomState);
            romProc.setEditRotaryPosition(2);
            const bool latched2 = (romProc.getUiSnapshot().editRotaryPos == 2);
            romProc.setStateInformation(savedRomState.getData(), int(savedRomState.getSize()));
            const bool resetAfterRestore = (romProc.getUiSnapshot().editRotaryPos == 0);

            romProc.setEditRotaryPosition(5);
            const bool reloaded = romProc.loadRomFromFile(tmpRom, false);
            const bool resetAfterReload = (romProc.getUiSnapshot().editRotaryPos == 0);
            const bool reseeded = reloaded && romProc.getProgramName(0) == "001 BA AlwMini";
            romProc.setStateInformation(savedRomState.getData(), int(savedRomState.getSize()));
            const auto& restoredBanks = romProc.patchManager().banks();
            const bool restoredFactoryOk = reseeded
                && romProc.getProgramName(0) == "001 TestFact01"
                && restoredBanks.size() >= 3
                && restoredBanks[2].id == "sram_voices"
                && restoredBanks[2].patches.front().name == "001 TestFact01";
            check(restoredFactoryOk, "setStateInformation restores saved factory SRAM over seeded default bank");

            const juce::File tmpSram = juce::File::createTempFile(".an1x_sram.bin");
            bool restoredCustomOk = false;
            juce::MemoryBlock sramMb;
            if (romProc.exportSramBackup(tmpSram) && tmpSram.loadFileAsData(sramMb)
                && sramMb.getSize() == openan1x::AN1xBoard::kSramSize) {
                std::memcpy(sramMb.getData(), "CustomSram", 10);
                if (tmpSram.replaceWithData(sramMb.getData(), sramMb.getSize()) && romProc.importSramBackup(tmpSram)) {
                    juce::MemoryBlock customState;
                    romProc.getStateInformation(customState);
                    if (romProc.loadRomFromFile(tmpRom, false) && romProc.getProgramName(0) == "001 BA AlwMini") {
                        romProc.setStateInformation(customState.getData(), int(customState.getSize()));
                        const auto& cb = romProc.patchManager().banks();
                        restoredCustomOk = romProc.getProgramName(0) == "001 CustomSram"
                            && cb.size() >= 3 && cb[2].id == "sram_voices"
                            && cb[2].patches.front().name == "001 CustomSram";
                    }
                }
            }
            tmpSram.deleteFile();
            check(restoredCustomOk, "setStateInformation restores saved custom SRAM over seeded default bank");

            romResetFlowOk = loaded && latched4 && resetAfterFactory && latched3 && resetAfterDiag &&
                             latched2 && resetAfterRestore && reloaded && resetAfterReload;
        }
        tmpRom.deleteFile();
        check(romResetFlowOk,
              "ROM-loaded editRotaryPos_ resets cleanly across factoryReset, diagnosticMode, setStateInformation, and reload");
    }

    // 11. Patch browser popup anchors to preset bar rect (not full 1340x610 panel) and watches An1xPanel deletion
    {
        const auto presetAnchor = ed.panel().getPresetBarRect().withTrimmedRight(52.0f).toNearestInt();
        const auto opts = ed.panel().makePatchBrowserOptions(&ed.panel(), presetAnchor);
        const auto area = opts.getTargetScreenArea();
        const bool anchorTight = (area.getWidth() == presetAnchor.getWidth() &&
                                  area.getHeight() == presetAnchor.getHeight() &&
                                  area.getHeight() < 40);
        const bool watchesDeletion = opts.getParentComponent() == nullptr &&
                                     opts.getTargetComponent() == &ed.panel();
        check(anchorTight && watchesDeletion,
              "Patch browser popup anchors tightly to top-bar preset pill rather than full panel bounds");
    }

    // 12. Live PopupMenu open with AN1xLookAndFeel + immediate OpenAN1xEditor teardown dismisses cleanly
    {
        auto tempEd = std::unique_ptr<OpenAN1xEditor>(static_cast<OpenAN1xEditor*>(proc.createEditor()));
        const auto anchor = tempEd->panel().getPresetBarRect().withTrimmedRight(52.0f).toNearestInt();
        const int modalsBefore = juce::ModalComponentManager::getInstance()->getNumModalComponents();
        tempEd->panel().openPatchBrowser(&tempEd->panel(), anchor);
        const int modalsWhileOpen = juce::ModalComponentManager::getInstance()->getNumModalComponents();
        tempEd.reset(); // ~OpenAN1xEditor and ~An1xPanel must dismiss active menus cleanly
        // Pump the message loop across multiple slices so macOS CFRunLoop / ModalComponentManager
        // delivers deferred async showMenuAsync callback & MenuWindow cleanup before asserting.
        for (int i = 0; i < 15; ++i)
            juce::MessageManager::getInstance()->runDispatchLoopUntil(50);
        for (int waitMs = 750; waitMs < 2500; waitMs += 50) {
            if (juce::ModalComponentManager::getInstance()->getNumModalComponents() <= modalsBefore)
                break;
            juce::MessageManager::getInstance()->runDispatchLoopUntil(50);
        }
        const int modalsAfterReset = juce::ModalComponentManager::getInstance()->getNumModalComponents();
        const bool anyMenuLeft = juce::PopupMenu::dismissAllActiveMenus();
        check(modalsWhileOpen > modalsBefore && modalsAfterReset == modalsBefore && !anyMenuLeft,
              "OpenAN1xEditor teardown dismisses live PopupMenu and runs post-destroy async callback safely");
    }

    // 13. File drag-and-drop filters unrelated files and loads ROMs before SysEx banks
    {
        const auto plan = OpenAN1xEditor::classifyDroppedFiles({
            "README.txt", "bank.syx", ".DS_Store", "AN1x-1.04.BIN", "extra.zip"
        });
        const bool planOk = (plan.romFiles.size() == 2 &&
                             plan.romFiles[0] == "AN1x-1.04.BIN" &&
                             plan.romFiles[1] == "extra.zip" &&
                             plan.sysexFiles.size() == 1 &&
                             plan.sysexFiles[0] == "bank.syx");
        check(planOk, "classifyDroppedFiles ignores unrelated files and orders ROMs before .syx");
    }

    // 14. Phase 0-3 commercial suite checks: MidiOutFramer, Live Edit Buffer, Scene Swap, .an1/.syx, QWERTY OFF, Overlays
    {
        suite::MidiOutFramer<> framer;
        juce::MidiBuffer out;
        const uint8_t stream[] = { 0xF0, 0x43, 0x00, 0x5C, 0xF8, 0x10, 0xF7, 0xB0, 0x4A, 0x55 };
        for (uint8_t b : stream) framer.pushByteToMidiBuffer(b, 0, out);
        int syx = 0, clk = 0, cc = 0;
        for (const auto m : out) {
            if (m.getMessage().isSysEx()) ++syx;
            else if (m.getMessage().isMidiClock()) ++clk;
            else if (m.getMessage().isController()) ++cc;
        }
        check(syx == 1 && clk == 1 && cc == 1, "MidiOutFramer streams SysEx + interleaved clock + CC cleanly");

        OpenAN1xProcessor p1;
        p1.prepareToPlay(48000.0, 256);
        if (p1.getUiSnapshot().romLoaded) {
            const auto& b0 = p1.patchManager().banks();
            const auto* factPtr = p1.patchManager().findByUri("rom_factory::001");
            const auto* bundledPtr = p1.patchManager().findByUri("alan_m_bank_a::001");
            const auto snap0 = p1.getUiSnapshot();
            const bool liveSeeded = p1.getCurrentProgram() == 0
                && p1.getProgramName(0) == "001 BA AlwMini"
                && snap0.currentVoiceName == "BA AlwMini"
                && snap0.lcdText.contains("BA AlwMini")
                && b0.size() >= 3 && b0[0].id == "alan_m_bank_a" && b0[1].id == "rom_factory"
                && factPtr != nullptr && factPtr->name == "001 Relaxx";
            const bool loadedFact = factPtr != nullptr && p1.loadPatchRecord(suite::PatchRecord(*factPtr))
                && p1.getCurrentProgram() == 0
                && p1.getUiSnapshot().currentVoiceName == "Relaxx"
                && p1.getProgramName(0) == "001 BA AlwMini"
                && p1.patchManager().recents().isEmpty();
            const bool reloadedBundled = bundledPtr != nullptr && p1.loadPatchRecord(suite::PatchRecord(*bundledPtr))
                && p1.getCurrentProgram() == 0
                && p1.getUiSnapshot().currentVoiceName == "BA AlwMini"
                && p1.patchManager().recents().isEmpty();
            check(liveSeeded && loadedFact && reloadedBundled,
                  "Real ROM boots to seeded '001 BA AlwMini', auditions 'rom_factory::001' on slot 0, and returns cleanly");
        }
        const size_t s1Rel = openan1x::AN1xBoard::kScene1Offset - openan1x::AN1xBoard::kEditBufOffset;
        const size_t s2Rel = openan1x::AN1xBoard::kScene2Offset - openan1x::AN1xBoard::kEditBufOffset;
        p1.writeEditBufferByte(s1Rel + 5, 0x5Au);
        p1.writeEditBufferByte(s2Rel + 5, 0x2Bu);
        p1.swapScenes();
        check(p1.readEditBufferByte(s1Rel + 5) == 0x2Bu && p1.readEditBufferByte(s2Rel + 5) == 0x5Au,
              "Scene 1 <-> Scene 2 swap exchanges exact SRAM edit buffer bytes");

        juce::MemoryBlock state;
        p1.getStateInformation(state);
        OpenAN1xProcessor p2;
        p2.prepareToPlay(48000.0, 256);
        p2.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
        check(p2.readEditBufferByte(s1Rel + 5) == 0x2Bu && p2.readEditBufferByte(s2Rel + 5) == 0x5Au,
              "Live unsaved SRAM edit buffer survives DAW state round-trip");

        // Bit 7 of a FreeEG byte must survive the export.
        const auto tmpSyx = juce::File::createTempFile(".an1x_export.syx");
        const uint8_t savedEg = p1.readEditBufferByte(0x0100u);
        p1.writeEditBufferByte(0x0100u, 0xA5u);
        juce::MemoryBlock exported;
        const bool syxOk = p1.exportCurrentVoiceSysex(tmpSyx) && tmpSyx.loadFileAsData(exported);
        const auto* f = static_cast<const uint8_t*>(exported.getData());
        bool frameOk = exported.getSize() == 1953u && f[0] == 0xF0u && f[1952] == 0xF7u
                       && f[4] == 0x0Fu && f[5] == 0x16u && f[6] == 0x11u && f[8] == 0x00u
                       && (((f[417] & 1u) << 7) | f[418]) == 0xA5u;
        uint32_t sum = 0;
        for (size_t i = 4; frameOk && i < 1952u; ++i) sum += f[i];
        frameOk = frameOk && (sum & 0x7Fu) == 0u;
        if (frameOk && p1.getUiSnapshot().romLoaded) {
            OpenAN1xProcessor p3;
            p3.prepareToPlay(48000.0, 256);
            p3.loadSysexFromFile(tmpSyx);
            p3.setCurrentProgram(f[7] ^ 1);
            p3.setCurrentProgram(f[7]);
            frameOk = p3.readEditBufferByte(0x0100u) == 0xA5u;
        }
        tmpSyx.deleteFile();
        p1.writeEditBufferByte(0x0100u, savedEg);
        check(syxOk && frameOk, "Voice export writes a 1953-byte 11 <slot> 00 frame that the importers accept");

        // Verify Analog Unison Ensemble APVTS parameters & DSP stage
        {
            auto* uniOn = p1.apvts.getParameter("openam_unison_on");
            auto* uniMod = p1.apvts.getParameter("openam_unison_model");
            auto* uniVoices = p1.apvts.getParameter("openam_unison_voices");
            auto* uniDet = p1.apvts.getParameter("openam_unison_detune");
            auto* uniSpr = p1.apvts.getParameter("openam_unison_spread");
            const bool paramsExist = uniOn && uniMod && uniVoices && uniDet && uniSpr;
            suite::AnalogUnisonEnsemble ens;
            ens.prepare(48000.0);
            std::array<float, 256> testL{}, testR{};
            for (size_t i = 0; i < 256; ++i) {
                const float s = 0.35f * std::sin(float(i) * 0.12f);
                testL[i] = s;
                testR[i] = s;
            }
            suite::AnalogUnisonEnsemble::Params up;
            up.enabled = true;
            up.model = 1;
            up.voices = 6;
            up.detuneCents = 18.0f;
            up.spread = 0.85f;
            ens.process(testL.data(), testR.data(), 256, up);
            float stereoDiff = 0.0f;
            bool allFin = true;
            for (size_t i = 0; i < 256; ++i) {
                if (!std::isfinite(testL[i]) || !std::isfinite(testR[i])) allFin = false;
                stereoDiff = std::max(stereoDiff, std::fabs(testL[i] - testR[i]));
            }
            check(paramsExist && allFin && stereoDiff > 1e-3f,
                  "Analog Unison Ensemble APVTS parameters & stereo DSP stage verified");
        }

        // Verify Vop3Dsp EG release from peak (target 0x0200 disabled), near-target retrigger, and smooth flat hold
        {
            auto dspPtr = std::make_unique<openan1x::Vop3Dsp>();
            auto& dsp = *dspPtr;
            dsp.writeReg(openan1x::vop3reg::SELECT, 0);
            dsp.writeReg(openan1x::vop3reg::EG_TARGET, 511);
            dsp.writeReg(openan1x::vop3reg::EG_RATE, 0);
            dsp.writeReg(openan1x::vop3reg::EG_RATE, 0xFF);
            dsp.writeReg(openan1x::vop3reg::EG_TARGET, 0x0200);
            dsp.writeReg(openan1x::vop3reg::EG_AIM, 0);
            dsp.writeReg(openan1x::vop3reg::EG_RATE, 84);
            const bool peakRelUnfrozen = (dsp.getEg(0).flat == 0 && dsp.getEg(0).side == 0);
            std::vector<double> relSteps(882);
            std::generate(relSteps.begin(), relSteps.end(), [&] {
                dsp.runSample();
                return dsp.getEg(0).level;
            });
            const bool peakRelDecays = peakRelUnfrozen && relSteps.front() < 511.0
                                    && relSteps.back() > 10.0 && relSteps.back() < 300.0;

            dsp.writeReg(openan1x::vop3reg::EG_RATE, 0xFF);
            dsp.writeReg(openan1x::vop3reg::EG_TARGET, 255);
            dsp.writeReg(openan1x::vop3reg::EG_RATE, 0);
            dsp.writeReg(openan1x::vop3reg::EG_RATE, 0xFF);
            dsp.writeReg(openan1x::vop3reg::EG_TARGET, 256);
            dsp.writeReg(openan1x::vop3reg::EG_AIM, 405);
            dsp.writeReg(openan1x::vop3reg::EG_RATE, 54);
            const bool retrigUnfrozen = (dsp.getEg(0).flat == 0 && dsp.getEg(0).side == -1);
            std::vector<double> atkSteps(16);
            std::generate(atkSteps.begin(), atkSteps.end(), [&] {
                dsp.runSample();
                return dsp.getEg(0).level;
            });
            const bool retrigCrossed = retrigUnfrozen && atkSteps.front() == 256.0
                                    && (dsp.getDoneMask() & 1u) != 0u;

            dsp.writeReg(openan1x::vop3reg::EG_RATE, 0xFF);
            dsp.writeReg(openan1x::vop3reg::EG_TARGET, 255);
            dsp.writeReg(openan1x::vop3reg::EG_RATE, 0);
            dsp.writeReg(openan1x::vop3reg::EG_RATE, 0xFF);
            dsp.writeReg(openan1x::vop3reg::EG_TARGET, 256);
            dsp.writeReg(openan1x::vop3reg::EG_AIM, 256);
            dsp.writeReg(openan1x::vop3reg::EG_RATE, 54);
            constexpr int32_t kExpectedFlat = static_cast<int32_t>(openan1x::Vop3Dsp::FEG_FLAT_S * openan1x::Vop3Dsp::SR);
            const bool holdArmed = (dsp.getEg(0).flat == kExpectedFlat);
            double prevLv = dsp.getEg(0).level;
            double maxStep = 0.0;
            std::vector<double> holdSteps(static_cast<size_t>(kExpectedFlat));
            std::generate(holdSteps.begin(), holdSteps.end(), [&] {
                dsp.runSample();
                const double lv = dsp.getEg(0).level;
                maxStep = std::max(maxStep, std::fabs(lv - prevLv));
                prevLv = lv;
                return lv;
            });
            const bool holdSmooth = holdArmed && maxStep < 0.25 && dsp.getEg(0).level == 256.0
                                 && (dsp.getDoneMask() & 1u) != 0u;
            check(peakRelDecays && retrigCrossed && holdSmooth,
                  "Vop3Dsp EG avoids 0.78 s freeze on peak release/retrigger and eases flat holds without snap");
        }

        // Verify full processor + AnalogUnisonEnsemble smooth exponential release tail when live ROM is present
        if (p1.getUiSnapshot().romLoaded) {
            auto relProcPtr = std::make_unique<OpenAN1xProcessor>();
            auto& relProc = *relProcPtr;
            relProc.setPlayConfigDetails(0, 2, 48000.0, 480);
            relProc.prepareToPlay(48000.0, 480);
            if (const auto* brass = relProc.patchManager().findByUri("rom_factory::004"))
                relProc.loadPatchRecord(suite::PatchRecord(*brass));
            if (auto* fx = relProc.apvts.getParameter("fx_enabled"))
                fx->setValueNotifyingHost(0.0f);
            if (auto* uOn = relProc.apvts.getParameter("openam_unison_on"))
                uOn->setValueNotifyingHost(1.0f);
            if (auto* uVoices = relProc.apvts.getParameter("openam_unison_voices"))
                uVoices->setValueNotifyingHost(uVoices->convertTo0to1(6.0f));

            juce::AudioBuffer<float> win(2, 480);
            auto stepWin = [&](juce::MidiBuffer& midi, float* outPeak) {
                win.clear();
                relProc.processBlock(win, midi);
                midi.clear();
                if (outPeak != nullptr)
                    *outPeak = std::max(*outPeak, win.getMagnitude(0, 480));
                const float rL = win.getRMSLevel(0, 0, 480);
                const float rR = win.getRMSLevel(1, 0, 480);
                return std::sqrt(0.5f * (rL * rL + rR * rR));
            };

            juce::MidiBuffer midi;
            std::vector<float> settle(30);
            std::generate(settle.begin(), settle.end(), [&] { return stepWin(midi, nullptr); });
            midi.addEvent(juce::MidiMessage::controllerEvent(1, 72, 56), 0);
            std::vector<float> ccSettle(5);
            std::generate(ccSettle.begin(), ccSettle.end(), [&] { return stepWin(midi, nullptr); });

            midi.addEvent(juce::MidiMessage::noteOn(1, 60, juce::uint8(100)), 0);
            std::vector<float> holdRms(50);
            std::generate(holdRms.begin(), holdRms.end(), [&] { return stepWin(midi, nullptr); });
            const float sustainRms = 0.25f * (holdRms[46] + holdRms[47] + holdRms[48] + holdRms[49]);

            midi.addEvent(juce::MidiMessage::noteOff(1, 60), 0);
            std::vector<float> relRms(250);
            int winIdx = 0;
            float tailPeak = 0.0f;
            std::generate(relRms.begin(), relRms.end(), [&] {
                float* pkPtr = (winIdx >= 230) ? &tailPeak : nullptr;
                ++winIdx;
                return stepWin(midi, pkPtr);
            });

            auto toDb = [sustainRms](float rms) {
                return 20.0f * std::log10(std::max(rms, 1.0e-9f) / std::max(sustainRms, 1.0e-9f));
            };
            const int deepTailWins = static_cast<int>(std::count_if(relRms.begin(), relRms.end(), [&](float rms) {
                const float db = toDb(rms);
                return db >= -80.0f && db <= -55.0f;
            }));
            const bool hasCliff = std::adjacent_find(relRms.begin(), relRms.end(), [&](float prev, float next) {
                const float prevDb = toDb(prev);
                const float dropDb = prevDb - toDb(next);
                if (prevDb > -38.0f && next < 1.0e-4f) return true;
                return prevDb > -75.0f && dropDb > 12.0f;
            }) != relRms.end();
            check(sustainRms > 0.02f && !hasCliff && deepTailWins >= 10 && tailPeak < 1.0e-4f,
                  "MajorBrass dry + 6v AnalogUnisonEnsemble release fades smoothly through -55..-80 dB to silence");
        }

        const auto tmpAn1 = juce::File::createTempFile(".an1x_test.an1");
        std::vector<uint8_t> an1Data(16 + 0x0496u, 0x33u);
        std::memcpy(an1Data.data(), "AN1x", 4);
        an1Data[16 + 0x0368u + 3] = 0x6Cu;
        tmpAn1.replaceWithData(an1Data.data(), an1Data.size());
        const bool an1Ok = p1.loadAn1File(tmpAn1) && p1.readEditBufferByte(s1Rel + 3) == 0x6Cu;
        tmpAn1.deleteFile();
        check(an1Ok, "Legacy An1xEdit (.an1) voice import loads cleanly into live edit buffer");

        p1.rebuildPatchManagerBanks();
        const auto& banks = p1.patchManager().banks();
        const bool hasBundled = !banks.empty()
                                && banks.front().id == "alan_m_bank_a"
                                && banks.front().name == "Alan M Bank A"
                                && banks.front().readOnly
                                && banks.front().patches.size() == 128
                                && banks.front().patches.front().name == "001 BA AlwMini"
                                && banks.front().patches.back().name == "128 LD Saw 4 Y"
                                && !p1.renameUserPatchBank("alan_m_bank_a", "Renamed")
                                && !p1.deleteUserPatchBank("alan_m_bank_a")
                                && !p1.duplicateUserPatchBank("alan_m_bank_a");
        check(hasBundled, "Bundled read-only 'Alan M Bank A' (128) stays at top and rejects rename/delete/duplicate");
        if (hasBundled && !p1.getUiSnapshot().romLoaded) {
            check(!p1.loadPatchRecord(banks.front().patches.front()),
                  "Loading bundled preset degrades gracefully when no AN1x ROM is loaded");
        }

        check(!ed.getWantsKeyboardFocus(), "QWERTY keyboard capture OFF by default in plugin");
        ed.setBrowserOverlayVisible(true);
        ed.setSettingsOverlayVisible(true);
        ed.toggleDeepEditorOverlay();
        ed.toggleDeepEditorOverlay();
    }

    // 15. The longest release through the MDSP delay and reverb at their maximums falls below -60 dBFS within the tail.
    {
        const double tail = proc.getTailLengthSeconds();
        const double sr = openan1x::MdspEffects::kSampleRate;
        openan1x::MdspEffects fx;
        openan1x::MdspEffects::Params fxp;
        fxp.delayType = 4; // Tempo: 4 beats at 120 BPM plus 20 % is clipped to the 1.486 s delay buffer.
        fxp.delayTime = 10;
        fxp.delayTimeC = 84;
        fxp.delayTimeR = 84;
        fxp.delayFb = 198;
        fxp.delayLvl = 127;
        fxp.revType = 3; // Room 1 rings longest of the 8 reverb types.
        fxp.revTime = 69;
        fxp.revLvl = 127;
        fx.setParams(fxp);
        // 178 cycles fit into the 65,536-sample delay loop, so the echoes add in phase.
        const double hz = 178.0 * sr / 65536.0;
        // With the ROM, AEG Release 127 falls 60 dB in 71.6 s.
        const double releasePerSample = std::log(1.0e-3) / (71.6 * sr);
        const int noteOff = int(2.0 * sr);
        const int total = int((2.0 + tail + 5.0) * sr);
        int lastLoud = 0;
        for (int s = 0; s < total; ++s) {
            const double env = s < noteOff ? 1.0 : std::exp(releasePerSample * (s - noteOff));
            const auto x = float(env * std::sin(2.0 * juce::MathConstants<double>::pi * hz * s / sr));
            float l = 0.0f, r = 0.0f;
            fx.processSample(x, x, l, r);
            if (std::max(std::abs(l), std::abs(r)) >= 1.0e-3f) lastLoud = s;
        }
        const double ring = (lastLoud - noteOff) / sr;
        std::printf("Tail: output falls below -60 dBFS %.1f s after note-off; tail %.0f s\n", ring, tail);
        check(ring < tail, "The longest release through the MDSP delay and reverb at maximum ends within the tail");
    }

    // 16. AN1X-c10, AN1X-c9/c11, ATC1-c11, and overlay/button guard checks
    {
        check(an1xui::An1xPanel::formatKnobMatrixValue(0, 2, 0.0) == "VCO1"
                  && an1xui::An1xPanel::formatKnobMatrixValue(0, 4, 0.0) == "sine"
                  && an1xui::An1xPanel::formatKnobMatrixValue(1, 0, 0.0) == "ONLY"
                  && an1xui::An1xPanel::formatKnobMatrixValue(1, 3, 1.0) == "LFO2"
                  && an1xui::An1xPanel::formatKnobMatrixValue(2, 0, 0.30) == "Pulse"
                  && an1xui::An1xPanel::formatKnobMatrixValue(2, 2, 0.5) == "0 ct"
                  && an1xui::An1xPanel::formatKnobMatrixValue(4, 5, 0.0) == "LPF24"
                  && an1xui::An1xPanel::formatKnobMatrixValue(4, 5, 1.0) == "BEF"
                  && an1xui::An1xPanel::formatKnobMatrixValue(5, 6, 64.0 / 127.0) == "0"
                  && an1xui::An1xPanel::knobMatrixParamTitle(4, 5) == "MIX/VCF: VCF Type",
              "AN1X-c10: 8x8 knob matrix formats authentic AN1x parameter scales across groups");

        check(proc.midiCc().setParamFromText("master_volume", "50")
                  && std::fabs(proc.apvts.getRawParameterValue("master_volume")->load() - 0.50f) < 0.01f
                  && proc.midiCc().setParamFromText("openam_unison_spread", "75%")
                  && std::fabs(proc.apvts.getRawParameterValue("openam_unison_spread")->load() - 75.0f) < 0.1f
                  && proc.midiCc().setParamFromText("openam_unison_detune", "14 ct")
                  && std::fabs(proc.apvts.getRawParameterValue("openam_unison_detune")->load() - 14.0f) < 0.1f,
              "ATC1-c11: setParamFromText parses human-formatted %, ct, and 0..150% entries cleanly");
        proc.midiCc().resetParamToDefault("master_volume");

        const int minW = int(std::lround(double(OpenAN1xEditor::kWidth) * 0.65));
        const int minH = int(std::lround(double(OpenAN1xEditor::kHeight) * 0.65));
        ed.setSize(minW, minH);
        ed.setBrowserOverlayVisible(true);
        const bool escClosedBrowser = ed.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey));
        ed.setSettingsOverlayVisible(true);
        bool settingsFitsMin = false;
        int overlayMenuPresses = 0;
        for (auto* ch : ed.getChildren()) {
            if (auto* sd = dynamic_cast<suite::ExtendedSettingsDialog*>(ch); sd != nullptr && sd->isVisible()) {
                const auto shown = ed.getLocalArea(sd, sd->getLocalBounds());
                settingsFitsMin = ed.getLocalBounds().withTrimmedTop(OpenAN1xEditor::kToolbarH).contains(shown);
                std::function<void(juce::Component&)> testBtns = [&](juce::Component& root) {
                    if (auto* b = dynamic_cast<juce::Button*>(&root)) {
                        const auto saved = b->onClick;
                        b->onClick = [&overlayMenuPresses] { ++overlayMenuPresses; };
                        const auto at = b->getLocalBounds().getCentre().toFloat();
                        const auto now = juce::Time::getCurrentTime();
                        for (int mods : { int(juce::ModifierKeys::rightButtonModifier),
                                          juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::altModifier }) {
                            const juce::MouseEvent ev(juce::Desktop::getInstance().getMainMouseSource(), at,
                                                      juce::ModifierKeys(mods), 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                                      b, b, now, at, now, 1, false);
                            static_cast<juce::Component*>(b)->mouseDown(ev);
                            static_cast<juce::Component*>(b)->mouseUp(ev);
                        }
                        b->onClick = saved;
                    }
                    if (auto* tabs = dynamic_cast<juce::TabbedComponent*>(&root)) {
                        for (int i = 0; i < tabs->getNumTabs(); ++i)
                            if (auto* page = tabs->getTabContentComponent(i)) testBtns(*page);
                    }
                    for (auto* sub : root.getChildren()) testBtns(*sub);
                };
                testBtns(*sd);
            }
        }
        const bool escClosedSettings = ed.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey));
        ed.setSize(OpenAN1xEditor::kWidth, OpenAN1xEditor::kHeight);
        check(escClosedBrowser && escClosedSettings && settingsFitsMin && overlayMenuPresses == 0,
              "Overlays fit at 65% zoom, close on Esc, and ignore right-click/Alt-click on all buttons");

        // Wave 2: All parameters round-trip getText <-> getValueForText & bare "0", CC override clears at default,
        // Setup reopen refreshes live settings, and An1xKeyboard ignores right/Alt down and secondary right mouseUp.
        bool allParamRtOk = true;
        for (auto* baseParam : proc.getParameters()) {
            auto* rp = dynamic_cast<juce::RangedAudioParameter*>(baseParam);
            if (rp == nullptr) continue;
            for (const float step : { 0.0f, 0.5f, 1.0f }) {
                const auto txt = rp->getText(step, 64).trim();
                const float parsed = rp->getValueForText(txt);
                if (!std::isfinite(parsed) || rp->getText(std::clamp(parsed, 0.0f, 1.0f), 64).trim() != txt) {
                    std::printf("    PARAM RT FAIL %s: step=%.2f txt='%s' parsed=%.4f\n",
                                rp->paramID.toRawUTF8(), step, txt.toRawUTF8(), parsed);
                    allParamRtOk = false;
                }
            }
            if (!std::isfinite(rp->getValueForText("0")))
                allParamRtOk = false;
        }
        check(allParamRtOk, "All AN1x parameters round-trip getText <-> getValueForText and bare '0'");

        proc.midiCc().resetParamToDefault("master_volume");
        proc.midiCc().assignCc("master_volume", 7);
        proc.midiCc().applyCc(7, 0);
        const bool ccOverrode = proc.midiCc().valueFor("master_volume") < 0.05f;
        proc.midiCc().resetParamToDefault("master_volume");
        const bool ccCleared = std::fabs(proc.midiCc().valueFor("master_volume") - 1.0f) < 0.02f;
        proc.midiCc().assignCc("master_volume", -1);
        check(ccOverrode && ccCleared, "resetParamToDefault clears CC override even when host value is already at default");

        // Reopening ExtendedSettingsDialog reflects updated live settings / CC mappings.
        proc.midiCc().assignCc("knob_1", 74);
        ed.setSettingsOverlayVisible(true);
        bool sawCc74 = false;
        for (auto* ch : ed.getChildren()) {
            if (auto* sd = dynamic_cast<suite::ExtendedSettingsDialog*>(ch); sd != nullptr && sd->isVisible()) {
                std::function<void(juce::Component&)> scanLabels = [&](juce::Component& root) {
                    if (auto* l = dynamic_cast<juce::Label*>(&root); l != nullptr && l->getText().contains("CC74"))
                        sawCc74 = true;
                    if (auto* tabs = dynamic_cast<juce::TabbedComponent*>(&root)) {
                        for (int i = 0; i < tabs->getNumTabs(); ++i)
                            if (auto* page = tabs->getTabContentComponent(i)) scanLabels(*page);
                    }
                    for (auto* sub : root.getChildren()) scanLabels(*sub);
                };
                scanLabels(*sd);
            }
        }
        ed.setSettingsOverlayVisible(false);
        proc.midiCc().assignCc("knob_1", -1);
        check(sawCc74, "Reopening Setup refreshes live CC mapping summary from processor");

        an1xui::An1xKeyboard* kb = nullptr;
        for (auto* ch : ed.panel().getChildren())
            if (auto* k = dynamic_cast<an1xui::An1xKeyboard*>(ch)) kb = k;
        bool kbGuardOk = kb != nullptr;
        if (kb != nullptr) {
            proc.keyboardState.allNotesOff(1);
            const auto pt = kb->getLocalBounds().getCentre().toFloat();
            const auto now = juce::Time::getCurrentTime();
            auto src = juce::Desktop::getInstance().getMainMouseSource();
            auto mk = [&](juce::Point<float> p, int m) {
                return juce::MouseEvent(src, p, juce::ModifierKeys(m), 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, kb, kb, now, p, now, 1, false);
            };
            kb->mouseDown(mk(pt, juce::ModifierKeys::rightButtonModifier));
            kb->mouseDown(mk(pt, juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::altModifier));
            for (int n = 36; n <= 96; ++n)
                if (proc.keyboardState.isNoteOn(1, n)) kbGuardOk = false;
            kb->mouseDown(mk(pt, juce::ModifierKeys::leftButtonModifier));
            int heldNote = -1;
            for (int n = 36; n <= 96; ++n)
                if (proc.keyboardState.isNoteOn(1, n)) heldNote = n;
            kb->mouseUp(mk(pt, juce::ModifierKeys::rightButtonModifier));
            if (heldNote < 0 || !proc.keyboardState.isNoteOn(1, heldNote))
                kbGuardOk = false;
            kb->mouseDrag(mk({ -20.0f, -20.0f }, juce::ModifierKeys::leftButtonModifier));
            if (heldNote >= 0 && proc.keyboardState.isNoteOn(1, heldNote))
                kbGuardOk = false;
            kb->mouseUp(mk({ -20.0f, -20.0f }, juce::ModifierKeys::leftButtonModifier));
        }
        check(kbGuardOk, "An1xKeyboard ignores right/Alt down, ignores secondary right mouseUp, and releases off-keybed drag");
    }

    // 17. 3-board 30-voice polyphony default, telemetry, idle-gating, and >=24 simultaneous note routing
    {
        check(proc.isExpandedPolyphony()
                  && proc.buildHardwareRomInfo().dspTelemetry.contains("Poly 30v"),
              "30-voice expanded polyphony (3 stacked boards) is enabled by default and reported in telemetry");

        const auto synthRom = makeSynthRom();
        const juce::File tmpRom = juce::File::createTempFile(".an1x_poly30.bin");
        bool polyProcOk = false;
        if (tmpRom.replaceWithData(synthRom.data(), synthRom.size())) {
            OpenAN1xProcessor polyProc;
            polyProc.setPlayConfigDetails(0, 2, 48000.0, 256);
            polyProc.prepareToPlay(48000.0, 256);
            if (polyProc.loadRomFromFile(tmpRom, false, false)) {
                // Idle extra boards must not step when no notes or sync events arrive
                juce::AudioBuffer<float> buf(2, 256);
                juce::MidiBuffer midi;
                polyProc.processBlock(buf, midi);
                polyProc.processBlock(buf, midi);
                const bool idleZeroSteps = polyProc.getExtraBoardRenderedSamples(0) == 0
                                           && polyProc.getExtraBoardRenderedSamples(1) == 0;

                // 24 simultaneous notes wake Boards 1 & 2 cleanly
                std::array<int, 24> chord24{};
                std::iota(chord24.begin(), chord24.end(), 48);
                std::for_each(chord24.begin(), chord24.end(), [&](int n) {
                    midi.addEvent(juce::MidiMessage::noteOn(1, n, juce::uint8(100)), 0);
                });
                polyProc.processBlock(buf, midi);
                midi.clear();
                const bool extrasWoke = polyProc.getExtraBoardRenderedSamples(0) == 256
                                        && polyProc.getExtraBoardRenderedSamples(1) == 256;

                std::for_each(chord24.begin(), chord24.end(), [&](int n) {
                    midi.addEvent(juce::MidiMessage::noteOff(1, n), 0);
                });
                polyProc.processBlock(buf, midi);
                midi.clear();
                polyProcOk = idleZeroSteps && extrasWoke;
            }
        }
        tmpRom.deleteFile();
        check(polyProcOk, "Idle extra boards consume zero steps and wake on 24-note chords");

        const auto& edChildren = ed.getChildren();
        const auto hbIt = std::find_if(edChildren.begin(), edChildren.end(),
                                       [](juce::Component* ch) { return dynamic_cast<suite::HoverInfoBar*>(ch) != nullptr; });
        suite::HoverInfoBar* hoverBar = nullptr;
        if (hbIt != edChildren.end())
            hoverBar = dynamic_cast<suite::HoverInfoBar*>(*hbIt);
        const juce::String expectedVer = "v" JucePlugin_VersionString;
        bool verOk = hoverBar != nullptr && hoverBar->versionText() == expectedVer;
        if (hoverBar != nullptr) {
            hoverBar->setVersionText("v9.9.9");
            verOk = verOk && hoverBar->versionText() == "v9.9.9";
            hoverBar->setVersionText(expectedVer);
            verOk = verOk && hoverBar->versionText() == expectedVer;
        }
        check(verOk, "HoverInfoBar displays JucePlugin_VersionString and supports setVersionText");
    }

    // 18. Interactive MIDI Learn: CC 120-123 guard, CC 64 capture through processBlock, host notify, unlearn, banner & Esc priority
    {
        auto& cc = proc.midiCc();
        cc.cancelLearn();
        cc.assignCc("knob_1", -1);
        cc.assignCc("master_volume", -1);
        const int baseChildren = ed.getNumChildComponents();

        cc.startLearn("knob_1", &ed.panel());
        ed.syncFromProcessor();
        const bool armedOk = cc.isLearning()
            && cc.isLearning("knob_1")
            && cc.learningParamId() == "knob_1"
            && cc.learningDisplayName() == "Control Knob 1"
            && ed.getNumChildComponents() == baseChildren + 1;

        juce::AudioBuffer<float> buf(2, 64);
        juce::MidiBuffer midi;
        for (int modeCc : { 120, 121, 123 }) {
            midi.clear();
            midi.addEvent(juce::MidiMessage::controllerEvent(1, modeCc, 0), 0);
            buf.clear();
            proc.processBlock(buf, midi);
        }
        const bool modeCcIgnored = cc.isLearning("knob_1") && cc.assignment("knob_1") == -1;

        midi.clear();
        midi.addEvent(juce::MidiMessage::controllerEvent(1, 64, 96), 0);
        buf.clear();
        proc.processBlock(buf, midi);
        const float expectedVal = 96.0f / 127.0f;
        const bool capturedCc64 = !cc.isLearning()
            && cc.assignment("knob_1") == 64
            && cc.hasMapping(64)
            && std::fabs(cc.valueFor("knob_1") - expectedVal) < 0.02f;
        const bool hostNotifiedOnce = cc.flushHostNotification() && !cc.flushHostNotification();

        cc.assignCc("knob_1", -1);
        const bool unlearned = cc.assignment("knob_1") == -1 && !cc.hasMapping(64);
        cc.cancelLearn();

        // Esc cancels active MIDI Learn BEFORE closing overlays and detaches LearnBanner cleanly.
        ed.setBrowserOverlayVisible(true);
        const int childrenWithOverlay = ed.getNumChildComponents();
        cc.startLearn("master_volume", &ed.panel());
        const bool bannerAttached = ed.getNumChildComponents() == childrenWithOverlay + 1;
        const bool escHandledLearn = ed.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey));
        const bool cancelledWithoutClosingOverlay = !cc.isLearning()
            && ed.getNumChildComponents() == childrenWithOverlay;
        ed.setBrowserOverlayVisible(false);
        cc.resetParamToDefault("knob_1");
        cc.resetParamToDefault("master_volume");
        ed.syncFromProcessor();
        check(armedOk && modeCcIgnored && capturedCc64 && hostNotifiedOnce && unlearned
                  && bannerAttached && escHandledLearn && cancelledWithoutClosingOverlay,
              "Interactive MIDI Learn guards CC 120-123, captures CC 64 in processBlock, applies value, notifies host, unlearns, and cancels banner on Esc");
    }
}

static void verifyLayoutInvariants(OpenAN1xEditor& ed) {
    const juce::Rectangle<int> full(0, 0, OpenAN1xEditor::kWidth, OpenAN1xEditor::kHeight);
    const auto rects = ed.panel().getInteractiveChildBounds();
    check(rects.size() >= 41, "All interactive controls registered in layout (incl. CTRL morph)");

    bool allInside = true;
    bool noOverlap = true;
    for (size_t i = 0; i < rects.size(); ++i) {
        if (rects[i].isEmpty() || !full.contains(rects[i])) {
            std::printf("    OUT OF BOUNDS child #%zu: (%d,%d %dx%d)\n",
                        i, rects[i].getX(), rects[i].getY(), rects[i].getWidth(), rects[i].getHeight());
            allInside = false;
        }
        for (size_t j = i + 1; j < rects.size(); ++j) {
            if (rects[i].intersects(rects[j])) {
                std::printf("    OVERLAP child #%zu (%d,%d %dx%d) vs #%zu (%d,%d %dx%d)\n",
                            i, rects[i].getX(), rects[i].getY(), rects[i].getWidth(), rects[i].getHeight(),
                            j, rects[j].getX(), rects[j].getY(), rects[j].getWidth(), rects[j].getHeight());
                noOverlap = false;
            }
        }
    }
    check(allInside, "Every interactive control lies strictly within logical panel bounds");
    check(noOverlap, "Zero bounding-box overlaps among interactive sibling controls");

    // Verify clean aspect-locked resizing across full 65%..150% range
    bool resizeOk = true;
    for (float s : { 0.65f, 0.75f, 1.25f, 1.50f, 1.0f }) {
        const int tw = int(std::lround(float(OpenAN1xEditor::kWidth) * s));
        const int th = int(std::lround(float(OpenAN1xEditor::kHeight) * s));
        ed.setSize(tw, th);
        if (ed.getWidth() != tw || ed.getHeight() != th) resizeOk = false;
    }
    check(resizeOk, "Editor resizes cleanly across 65%, 75%, 100%, 125%, and 150%");
}

// Host-style stuck-note checks: drive processBlock like a DAW and require silence once
// every note is released. They need the real firmware ROM in OPENAN1X_TEST_ROM.
static constexpr int kHostBlock = 256;
static constexpr float kSilence = 1.0e-4f;
static constexpr int kChord10[10] = { 48, 52, 55, 59, 60, 64, 67, 71, 72, 76 };

static float renderReleaseTail(OpenAN1xProcessor& proc, double seconds) {
    juce::AudioBuffer<float> buf(2, kHostBlock);
    const int blocks = int(seconds * 48000.0 / kHostBlock);
    float tailPeak = 0.0f;
    for (int b = 0; b < blocks; ++b) {
        juce::MidiBuffer none;
        proc.processBlock(buf, none);
        if (b >= blocks - 20) tailPeak = juce::jmax(tailPeak, buf.getMagnitude(0, kHostBlock));
    }
    return tailPeak;
}

static void processWithMidi(OpenAN1xProcessor& proc, juce::MidiBuffer& midi, int numSamples) {
    juce::AudioBuffer<float> buf(2, numSamples);
    proc.processBlock(buf, midi);
}

static void playNotes(OpenAN1xProcessor& proc, std::initializer_list<int> notes, bool on, int channel = 1) {
    juce::MidiBuffer midi;
    for (int n : notes)
        midi.addEvent(on ? juce::MidiMessage::noteOn(channel, n, juce::uint8(100)) : juce::MidiMessage::noteOff(channel, n), 0);
    processWithMidi(proc, midi, kHostBlock);
}

static void checkReleased(OpenAN1xProcessor& proc, const char* what) {
    const float tail = renderReleaseTail(proc, 3.0);
    std::printf("  %s: tail peak %.6f\n", what, tail);
    check(tail < kSilence, what);
    proc.sendAllNotesOff();
    renderReleaseTail(proc, 1.0);
}

static void verifyStuckNotes(const juce::File& rom) {
    OpenAN1xProcessor proc;
    proc.setPlayConfigDetails(0, 2, 48000.0, kHostBlock);
    proc.prepareToPlay(48000.0, kHostBlock);
    check(proc.loadRomFromFile(rom, false), "Loaded AN1x ROM for stuck-note checks");
    if (auto* fx = proc.apvts.getParameter("fx_enabled")) fx->setValueNotifyingHost(0.0f);

    {
        juce::MidiBuffer on;
        for (int n : kChord10) on.addEvent(juce::MidiMessage::noteOn(1, n, juce::uint8(100)), 0);
        processWithMidi(proc, on, kHostBlock);
        const float held = renderReleaseTail(proc, 0.5);
        std::printf("  chord held peak %.4f\n", held);
        check(held > 0.01f, "10-note chord sounds while held");
        juce::MidiBuffer off;
        for (int n : kChord10) off.addEvent(juce::MidiMessage::noteOff(1, n), kHostBlock - 1);
        processWithMidi(proc, off, kHostBlock);
        checkReleased(proc, "10-note chord on at sample 0 and off at the last sample releases");
    }
    for (int bs : { 1, 7, 4096 }) {
        juce::MidiBuffer on;
        for (int n : kChord10) on.addEvent(juce::MidiMessage::noteOn(1, n, juce::uint8(100)), bs - 1);
        processWithMidi(proc, on, bs);
        renderReleaseTail(proc, 0.2);
        juce::MidiBuffer off;
        for (int n : kChord10) off.addEvent(juce::MidiMessage::noteOff(1, n), 0);
        processWithMidi(proc, off, bs);
        checkReleased(proc, bs == 1 ? "chord at block size 1 releases" : (bs == 7 ? "chord at block size 7 releases" : "chord at block size 4096 releases"));
    }
    {
        juce::MidiBuffer midi;
        midi.addEvent(juce::MidiMessage::noteOn(1, 60, juce::uint8(100)), 0);
        midi.addEvent(juce::MidiMessage::noteOn(1, 60, juce::uint8(100)), 10);
        processWithMidi(proc, midi, kHostBlock);
        renderReleaseTail(proc, 0.2);
        playNotes(proc, { 60 }, false);
        playNotes(proc, { 60 }, false);
        checkReleased(proc, "same key twice on, twice off releases");
    }
    {
        juce::MidiBuffer midi;
        midi.addEvent(juce::MidiMessage::noteOn(1, 62, juce::uint8(100)), 0);
        midi.addEvent(juce::MidiMessage::noteOn(1, 62, juce::uint8(0)), 100);
        midi.addEvent(juce::MidiMessage::noteOff(1, 64), 120);
        midi.addEvent(juce::MidiMessage::noteOn(1, 64, juce::uint8(100)), 120);
        midi.addEvent(juce::MidiMessage::noteOn(1, 65, juce::uint8(100)), 130);
        midi.addEvent(juce::MidiMessage::noteOff(1, 65), 130);
        processWithMidi(proc, midi, kHostBlock);
        renderReleaseTail(proc, 0.2);
        playNotes(proc, { 64 }, false);
        checkReleased(proc, "velocity-0 note-on and same-sample on/off pairs release");
    }
    {
        juce::MidiBuffer on;
        for (int n = 40; n < 56; ++n) on.addEvent(juce::MidiMessage::noteOn(1, n, juce::uint8(100)), (n - 40) * 8);
        processWithMidi(proc, on, kHostBlock);
        renderReleaseTail(proc, 0.3);
        juce::MidiBuffer off;
        for (int n = 40; n < 56; ++n) off.addEvent(juce::MidiMessage::noteOff(1, n), (n - 40) * 8);
        processWithMidi(proc, off, kHostBlock);
        checkReleased(proc, "16 notes over 10-voice polyphony release");
    }
    {
        juce::MidiBuffer down;
        down.addEvent(juce::MidiMessage::controllerEvent(1, 64, 127), 0);
        processWithMidi(proc, down, kHostBlock);
        playNotes(proc, { 60, 64, 67 }, true);
        playNotes(proc, { 60, 64, 67 }, false);
        playNotes(proc, { 60 }, true);
        juce::MidiBuffer toggles;
        toggles.addEvent(juce::MidiMessage::controllerEvent(1, 64, 0), 0);
        toggles.addEvent(juce::MidiMessage::controllerEvent(1, 64, 100), 50);
        toggles.addEvent(juce::MidiMessage::noteOff(1, 60), 60);
        toggles.addEvent(juce::MidiMessage::controllerEvent(1, 64, 63), 200);
        processWithMidi(proc, toggles, kHostBlock);
        checkReleased(proc, "sustain pedal toggles and re-strikes release");
    }
    {
        playNotes(proc, { 60, 64, 67 }, true);
        juce::MidiBuffer pc;
        pc.addEvent(juce::MidiMessage::programChange(1, 3), 0);
        processWithMidi(proc, pc, kHostBlock);
        renderReleaseTail(proc, 0.5);
        playNotes(proc, { 60, 64, 67 }, false);
        checkReleased(proc, "MIDI program change with keys held, then note-offs, releases");
    }
    {
        playNotes(proc, { 60, 64, 67 }, true);
        proc.setCurrentProgram(5);
        playNotes(proc, { 60, 64, 67 }, false);
        checkReleased(proc, "setCurrentProgram with keys held, then note-offs, releases");
    }
    {
        playNotes(proc, { 60, 64, 67 }, true);
        proc.prepareToPlay(48000.0, 512);
        playNotes(proc, { 60, 64, 67 }, false);
        checkReleased(proc, "prepareToPlay with keys held, then note-offs, releases");
    }
    {
        playNotes(proc, { 60, 64, 67 }, true);
        juce::MidiBuffer cc;
        cc.addEvent(juce::MidiMessage::controllerEvent(1, 123, 0), 0);
        processWithMidi(proc, cc, kHostBlock);
        checkReleased(proc, "CC 123 releases held notes");
        playNotes(proc, { 60, 64, 67 }, true);
        juce::MidiBuffer cc2;
        cc2.addEvent(juce::MidiMessage::controllerEvent(1, 120, 0), 0);
        processWithMidi(proc, cc2, kHostBlock);
        checkReleased(proc, "CC 120 silences held notes");
    }
    {
        playNotes(proc, { 60, 64 }, true, 2);
        playNotes(proc, { 60, 64 }, false, 2);
        checkReleased(proc, "notes on channel 2 release");
    }
    // The host audio thread sleeps between blocks, so a state save on another thread can hold the board lock.
    {
        std::atomic<bool> stopSaving{ false };
        std::thread saver([&] {
            while (!stopSaving.load()) {
                juce::MemoryBlock state;
                proc.getStateInformation(state);
            }
        });
        for (int i = 0; i < 40; ++i) {
            playNotes(proc, { 48 + i % 24 }, true);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
            playNotes(proc, { 48 + i % 24 }, false);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        stopSaving.store(true);
        saver.join();
        checkReleased(proc, "notes played while another thread saves state release");
    }
    {
        playNotes(proc, { 60 }, true);
        renderReleaseTail(proc, 0.2);
        juce::AudioBuffer<float> buf(2, kHostBlock);
        juce::MidiBuffer off;
        off.addEvent(juce::MidiMessage::noteOff(1, 60), 0);
        proc.processBlockBypassed(buf, off);
        checkReleased(proc, "note-off sent while the host bypasses the plugin releases the note");
    }
    // 24-voice real-ROM polyphony across 3 stacked boards: loudness parity, >=24 simultaneous voices, clean release & idle sleep
    {
        if (const auto* polyPatch = proc.patchManager().findByUri("rom_factory::016"))
            proc.loadPatchRecord(suite::PatchRecord(*polyPatch));
        if (auto* fx = proc.apvts.getParameter("fx_enabled")) fx->setValueNotifyingHost(0.0f);

        auto measureSingleNote = [&](bool expanded) {
            proc.setExpandedPolyphony(expanded);
            proc.sendAllNotesOff();
            renderReleaseTail(proc, 0.5);
            playNotes(proc, { 60 }, true);
            const float peak = renderReleaseTail(proc, 0.35);
            playNotes(proc, { 60 }, false);
            renderReleaseTail(proc, 1.5);
            return peak;
        };
        const float single10v = measureSingleNote(false);
        const float single30v = measureSingleNote(true);
        const bool loudnessMatches = single10v > 0.02f
                                     && std::fabs(single30v - single10v) < single10v * 0.15f;
        std::printf("  single-voice peak: 10v=%.4f 30v=%.4f\n", single10v, single30v);
        check(loudnessMatches, "Single-voice loudness with 3 stacked boards matches 1 board");

        std::array<int, 24> chord24{};
        std::iota(chord24.begin(), chord24.end(), 48);
        juce::MidiBuffer on24;
        std::for_each(chord24.begin(), chord24.end(), [&](int n) {
            on24.addEvent(juce::MidiMessage::noteOn(1, n, juce::uint8(96)), 0);
        });
        processWithMidi(proc, on24, kHostBlock);
        const float chordPeak = renderReleaseTail(proc, 0.4);
        const int active24 = proc.getUiSnapshot().activeVoices;
        std::printf("  24-note chord: peak=%.4f activeVoices=%d\n", chordPeak, active24);
        check(chordPeak > 0.05f && active24 >= 24, "24 simultaneous notes sound across 3 stacked boards without stealing");

        juce::MidiBuffer off24;
        std::for_each(chord24.begin(), chord24.end(), [&](int n) {
            off24.addEvent(juce::MidiMessage::noteOff(1, n), 0);
        });
        processWithMidi(proc, off24, kHostBlock);
        checkReleased(proc, "24-note chord across 3 boards releases cleanly to silence");

        const uint64_t b1Before = proc.getExtraBoardRenderedSamples(0);
        const uint64_t b2Before = proc.getExtraBoardRenderedSamples(1);
        renderReleaseTail(proc, 0.2);
        const bool extraSlept = proc.getExtraBoardRenderedSamples(0) == b1Before
                                && proc.getExtraBoardRenderedSamples(1) == b2Before;
        check(extraSlept, "Extra boards return to zero-step idle sleep after 24-note release tail decays");
    }
}

// ctest runs this with HOME set to a scratch folder named rom_search_home. It deletes only the files it names.
static int verifyRomSearch() {
    const auto home = juce::File::getSpecialLocation(juce::File::userHomeDirectory);
    if (home.getFileName() != "rom_search_home") {
        std::printf("SKIP: --rom-search runs only with HOME set to a scratch folder named rom_search_home\n");
        return 77;
    }
    const auto downloads = home.getChildFile("Downloads");
    for (int d = 0; d < 200; ++d)
        for (int f = 0; f < 100; ++f)
            downloads.getChildFile("folder" + juce::String(d)).getChildFile("file" + juce::String(f)).create();

    const double start = juce::Time::getMillisecondCounterHiRes();
    auto proc = std::make_unique<OpenAN1xProcessor>();
    const double ms = juce::Time::getMillisecondCounterHiRes() - start;
    std::printf("[INFO] Instance creation with no ROM and 20,000 files in 200 Downloads folders: %.0f ms\n", ms);
    check(ms < 1000.0 && !proc->getUiSnapshot().romLoaded, "Instance creation with no ROM and a large Downloads folder takes under 1 s");
    proc.reset();

    // Each ROM is the only one present while a new instance searches, and is deleted afterwards.
    const auto rom = makeSynthRom();
    const auto loadsFrom = [&rom](const juce::File& file) {
        juce::MemoryBlock data(rom.data(), rom.size());
        if (file.hasFileExtension("zip")) {
            juce::ZipFile::Builder zip;
            zip.addEntry(new juce::MemoryInputStream(rom.data(), rom.size(), false), 0, "AN1x.bin", juce::Time());
            juce::MemoryOutputStream out(data, false);
            zip.writeToStream(out, nullptr);
        }
        file.getParentDirectory().createDirectory();
        file.replaceWithData(data.getData(), data.getSize());
        const bool loaded = OpenAN1xProcessor().getUiSnapshot().romFilename == file.getFileName();
        file.deleteFile();
        return loaded;
    };
    const auto config = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
                            .getChildFile("OpenAM-AN1x").getChildFile("rom_path.txt");
    const auto savedRom = home.getChildFile("saved.bin");
    config.getParentDirectory().createDirectory();
    config.replaceWithText(savedRom.getFullPathName());
    check(loadsFrom(savedRom), "A ROM at the saved path loads");
    config.deleteFile();
    const auto documents = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory);
    check(loadsFrom(documents.getChildFile("OpenAM-AN1x/ROMs/v104/AN1x-docs.bin")), "A ROM in a Documents/OpenAM-AN1x/ROMs subfolder loads");
    check(loadsFrom(documents.getChildFile("OpenAN1x/ROMs/an1x-legacy.zip")), "A zipped ROM in Documents/OpenAN1x/ROMs loads");
    check(loadsFrom(downloads.getChildFile("AN1X-downloads.bin")), "A ROM in Downloads loads");
    check(!loadsFrom(downloads.getChildFile("folder199/AN1x-nested.bin")), "A ROM in a Downloads subfolder is not searched for");
    check(loadsFrom(juce::File::getSpecialLocation(juce::File::currentExecutableFile).getSiblingFile("an1x-exe.bin")),
          "A ROM in the executable folder loads");
    std::printf("OpenAN1xShot --rom-search: %s (%d failures)\n", gFails == 0 ? "PASS" : "FAIL", gFails);
    return gFails == 0 ? 0 : 1;
}

int main(int argc, char** argv) {
#if JUCE_LINUX
    juce::JUCEApplicationBase::createInstance = []() -> juce::JUCEApplicationBase* { return nullptr; };
#endif
    juce::ScopedJuceInitialiser_GUI gui;

    juce::String outPath = "docs/screenshots/preview.png";
    float scale = 2.0f;
    float uiZoom = 1.0f;
    int overlayKind = 0; // 1=browser, 2=settings, 3=deep
    bool demoMode = false;
    bool noRomPreview = false;
    bool verifyUiOnly = false;

    int positional = 0;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--verify-ui") == 0) {
            verifyUiOnly = true;
            demoMode = true;
            continue;
        }
        if (std::strcmp(argv[i], "--demo") == 0) {
            demoMode = true;
            continue;
        }
        if (std::strcmp(argv[i], "--norom") == 0) {
            noRomPreview = true;
            continue;
        }
        if (std::strcmp(argv[i], "--ui-zoom") == 0 && i + 1 < argc) {
            uiZoom = std::clamp(float(std::atof(argv[++i])), 0.65f, 1.50f);
            continue;
        }
        if (std::strcmp(argv[i], "--overlay") == 0 && i + 1 < argc) {
            overlayKind = std::atoi(argv[++i]);
            continue;
        }
        if (positional == 0) {
            outPath = argv[i];
            ++positional;
            continue;
        }
        if (positional == 1) {
            scale = float(std::atof(argv[i]));
            ++positional;
        }
    }

    if (argc > 1 && std::strcmp(argv[1], "--rom-search") == 0) return verifyRomSearch();

    if (argc > 1 && std::strcmp(argv[1], "--stuck-notes") == 0) {
        const char* romPath = std::getenv("OPENAN1X_TEST_ROM");
        if (romPath == nullptr || !juce::File(romPath).existsAsFile()) {
            std::printf("SKIP: set OPENAN1X_TEST_ROM to an AN1x v1.04 ROM to run --stuck-notes\n");
            return 77;
        }
        verifyStuckNotes(juce::File(romPath));
        std::printf("OpenAN1xShot --stuck-notes: %s (%d failures)\n", gFails == 0 ? "PASS" : "FAIL", gFails);
        return gFails == 0 ? 0 : 1;
    }

    std::printf("=== OpenAM-AN1x Host Verification & HiDPI Snapshot Tool ===\n");
    OpenAN1xProcessor proc;
    proc.setPlayConfigDetails(0, 2, 48000.0, 256);
    proc.prepareToPlay(48000.0, 256);

    static constexpr std::array<float, 8> kDemoKnobs = { 0.18f, 0.46f, 0.74f, 0.34f, 0.68f, 0.72f, 0.42f, 0.24f };
    static constexpr int kChord[7] = { 48, 55, 60, 62, 63, 67, 70 }; // C3 G3 C4 D4 Eb4 G4 Bb4

    auto snap = proc.getUiSnapshot();
    const bool hasLiveRom = snap.romLoaded && !demoMode && !noRomPreview;

    if (!hasLiveRom && !demoMode && !noRomPreview) {
        std::printf("  ERROR: Could not auto-discover AN1x ROM. Pass --demo or --norom for UI preview.\n");
        return 1;
    }

    if (hasLiveRom) {
        check(true, "Auto-discovered and booted AN1x v1.04 ROM");
        proc.setPanelSwitch(openan1x::AN1xBoard::SwitchId::Vcf, true);
        proc.setPanelSwitch(openan1x::AN1xBoard::SwitchId::Vcf, false);
        for (int i = 0; i < 8; ++i) {
            if (auto* p = proc.apvts.getParameter("knob_" + juce::String(i + 1))) {
                p->setValueNotifyingHost(kDemoKnobs[size_t(i)]);
            }
        }
        proc.setCurrentProgram(3); // Voice 004: MajorBrass

        juce::AudioBuffer<float> buf(2, 256);
        float peak = 0.0f;
        for (int b = 0; b < 64; ++b) {
            juce::MidiBuffer midi;
            if (b == 1) {
                for (int n : kChord) {
                    midi.addEvent(juce::MidiMessage::noteOn(1, n, juce::uint8(108)), 8);
                    proc.keyboardState.noteOn(1, n, 0.85f);
                }
            }
            buf.clear();
            proc.processBlock(buf, midi);
            peak = juce::jmax(peak, buf.getMagnitude(0, 256));
        }
        check(peak > 0.05f && peak <= 1.0f, "Audio output rendered cleanly through JUCE processBlock");
        juce::MemoryBlock state;
        proc.getStateInformation(state);
        check(state.getSize() > 200000, "State serialization captured full 256KB AN1x SRAM");
    }

    std::unique_ptr<OpenAN1xEditor> ed(static_cast<OpenAN1xEditor*>(proc.createEditor()));
    verifyLayoutInvariants(*ed);
    verifyHardwareAndUiContracts(proc, *ed);
    if (verifyUiOnly) {
        std::printf("OpenAN1xShot --verify-ui: %s (%d failures)\n", gFails == 0 ? "PASS" : "FAIL", gFails);
        return gFails == 0 ? 0 : 1;
    }

    if (demoMode && !hasLiveRom) {
        for (int n : kChord) proc.keyboardState.noteOn(1, n, 0.85f);
        ed->panel().applyPreviewSnapshot(makeDemoSnapshot(), kDemoKnobs);
        check(true, "Applied deterministic UI preview snapshot (--demo)");
    }
    if (!demoMode || hasLiveRom) {
        ed->syncFromProcessor();
    }
    ed->setSize(int(std::lround(float(OpenAN1xEditor::kWidth) * uiZoom)),
                int(std::lround(float(OpenAN1xEditor::kHeight) * uiZoom)));
    if (overlayKind == 1) ed->setBrowserOverlayVisible(true);
    if (overlayKind == 2) ed->setSettingsOverlayVisible(true);
    if (overlayKind == 3) ed->toggleDeepEditorOverlay();

    const int imgW = int(std::lround(float(ed->getWidth()) * scale));
    const int imgH = int(std::lround(float(ed->getHeight()) * scale));
    juce::Image img(juce::Image::ARGB, imgW, imgH, true);
    {
        juce::Graphics g(img);
        g.addTransform(juce::AffineTransform::scale(scale));
        ed->paintEntireComponent(g, true);
    }

    juce::File outFile(juce::File::getCurrentWorkingDirectory().getChildFile(outPath));
    outFile.getParentDirectory().createDirectory();
    outFile.deleteFile();
    juce::PNGImageFormat png;
    bool saved = false;
    if (auto os = outFile.createOutputStream()) {
        saved = png.writeImageToStream(img, *os);
    }
    check(saved, "Saved HiDPI editor screenshot PNG");
    std::printf("  Screenshot written to: %s (%dx%d)\n", outFile.getFullPathName().toRawUTF8(), imgW, imgH);

    for (int n : kChord) proc.keyboardState.noteOff(1, n, 0.0f);
    return gFails == 0 ? 0 : 1;
}
