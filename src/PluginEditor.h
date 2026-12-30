/* SPDX-License-Identifier: MPL-2.0 */
#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"
#include "suite/ExtendedSettingsDialog.h"
#include "suite/PatchBrowserComponent.h"
#include "suite/SuiteToolbar.h"
#include "ui/AN1xLcdView.h"
#include "ui/AN1xLook.h"
#include "ui/An1xKeyboard.h"

#include <array>
#include <functional>
#include <memory>
#include <utility>

namespace an1xui {

// The slider ignores right-click and Alt-click; knobHoverListener_ opens the menu for them.
// Shift-click (without drag) or Cmd/Ctrl-click triggers the AN1x knob push-switch preview on LCD.
class MenuClickGuardSlider final : public juce::Slider {
public:
    std::function<void()> onPushSwitch;
    std::function<void()> onDoubleClickReset;

    void mouseDown(const juce::MouseEvent& e) override {
        menuClick_ = e.mods.isPopupMenu() || e.mods.isAltDown() || e.mods.isMiddleButtonDown();
        if (menuClick_)
            return;
        if (onPushSwitch && e.mods.isCommandDown()) {
            pushClick_ = true;
            return;
        }
        shiftClickCandidate_ = static_cast<bool>(onPushSwitch) && e.mods.isShiftDown();
        juce::Slider::mouseDown(e);
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        if (menuClick_ || pushClick_)
            return;
        if (e.mouseWasDraggedSinceMouseDown())
            shiftClickCandidate_ = false;
        juce::Slider::mouseDrag(e);
    }
    void mouseUp(const juce::MouseEvent& e) override {
        if (e.mods.isRightButtonDown() && !e.mods.isLeftButtonDown()) {
            menuClick_ = false;
            return;
        }
        if (std::exchange(menuClick_, false))
            return;
        if (std::exchange(pushClick_, false)) {
            if (onPushSwitch && getLocalBounds().contains(e.getPosition()))
                onPushSwitch();
            return;
        }
        const bool fireShiftPush = std::exchange(shiftClickCandidate_, false)
                                   && !e.mouseWasDraggedSinceMouseDown()
                                   && getLocalBounds().contains(e.getPosition());
        juce::Slider::mouseUp(e);
        if (fireShiftPush && onPushSwitch)
            onPushSwitch();
    }
    void mouseDoubleClick(const juce::MouseEvent& e) override {
        if (e.mods.isPopupMenu() || e.mods.isAltDown() || e.mods.isMiddleButtonDown()
            || e.mods.isCommandDown() || e.mods.isShiftDown()) {
            return;
        }
        if (onDoubleClickReset)
            onDoubleClickReset();
        juce::Slider::mouseDoubleClick(e);
    }

private:
    bool menuClick_ = false;
    bool pushClick_ = false;
    bool shiftClickCandidate_ = false;
};

class An1xPanel : public juce::Component {
public:
    static constexpr int kWidth  = 1340;
    static constexpr int kHeight = 650;
    static constexpr int kDeckShiftY = 40;

    explicit An1xPanel(OpenAN1xProcessor& proc);
    ~An1xPanel() override;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;

    void syncFromProcessor();
    void applyPreviewSnapshot(const OpenAN1xProcessor::UiSnapshot& snap,
                              const std::array<float, 8>& knobValues);
    void clearPreviewOverride() { previewOverride_ = false; }
    void setCurrentScale(float scale);
    void setScrollWheelEnabled(bool enabled);

    std::function<void(float)> onScaleRequest;
    std::function<void(const juce::String&, const juce::String&, int, bool, bool, const juce::String&)> onHoverInfo;

    // Exposed for automated layout/overlap & interaction verification in headless snapshot tests
    std::vector<juce::Rectangle<int>> getInteractiveChildBounds() const;
    int getLastMovedKnob() const { return lastMovedKnob_; }
    juce::Rectangle<float> getPresetBarRect() const { return presetBarRect_; }
    juce::Rectangle<float> getSchematicRect() const { return schematicRect_; }
    juce::Rectangle<float> getMdspStripRect() const { return mdspStripRect_; }
    int hitTestSchematicStage(juce::Point<float> p) const;
    static juce::String getMdspRightLabel(bool romLoaded, bool fxActive, bool hovered);
    static juce::String knobMatrixParamTitle(int groupLedIdx, int knobIdx);
    static juce::String formatKnobMatrixValue(int groupLedIdx, int knobIdx, double norm0to1);
    void releaseLatchedSwitches();
    void releasePerformanceControls();
    juce::PopupMenu::Options makePatchBrowserOptions(juce::Component* target,
                                                     juce::Rectangle<int> localAnchor = {}) const;
    void openPatchBrowser(juce::Component* target, juce::Rectangle<int> localAnchor = {});

private:
    OpenAN1xProcessor& processor_;
    OpenAN1xProcessor::UiSnapshot snap_;
    AN1xLookAndFeel lookAndFeel_;
    AN1xLcdView lcdView_;
    EditRotaryControl editRotary_;

    // Top studio bar utilities & scale pills
    std::unique_ptr<An1xButton> prevVoiceBtn_;
    std::unique_ptr<An1xButton> nextVoiceBtn_;
    std::unique_ptr<An1xButton> loadRomBtn_;
    std::unique_ptr<An1xButton> factoryBtn_;
    std::unique_ptr<An1xButton> diagBtn_;
    std::unique_ptr<An1xButton> chordBtn_;
    std::unique_ptr<An1xButton> fxToggleBtn_;
    std::unique_ptr<An1xButton> panicBtn_;
    std::array<std::unique_ptr<An1xButton>, 3> scaleBtns_;

    // Authentic left inlay controls: Master Volume, Scene 1/2 + CTRL Morph, 8 Control Knobs
    MenuClickGuardSlider masterSlider_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> masterAttach_;
    std::unique_ptr<An1xButton> scene1Btn_;
    std::unique_ptr<An1xButton> scene2Btn_;
    std::unique_ptr<An1xButton> sceneCtrlBtn_;
    std::array<MenuClickGuardSlider, 8> knobs_;
    std::array<std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>, 8> knobAttachments_;
    struct HoverRepaintListener : public juce::MouseListener {
        An1xPanel& owner;
        explicit HoverRepaintListener(An1xPanel& o) : owner(o) {}
        void mouseEnter(const juce::MouseEvent& e) override {
            owner.notifySliderHover(e.eventComponent, true);
            owner.repaint();
        }
        void mouseExit(const juce::MouseEvent& e) override {
            owner.notifySliderHover(e.eventComponent, false);
            owner.repaint();
        }
        void mouseDown(const juce::MouseEvent& e) override {
            if (e.mods.isPopupMenu() || e.mods.isAltDown())
                owner.openSliderContextMenu(e.eventComponent);
        }
    } knobHoverListener_{ *this };

    void notifySliderHover(juce::Component* comp, bool entered);
    void openSliderContextMenu(juce::Component* comp);

    // 8 Color-coded Knob Parameter Group tiles inside black display bezel
    std::array<std::unique_ptr<An1xButton>, 8> groupBtns_;

    // Center-right Program Change keypad & 2x2 performance switches
    std::array<std::unique_ptr<An1xButton>, 12> keypadBtns_;
    std::unique_ptr<An1xButton> portaBtn_;
    std::unique_ptr<An1xButton> layerBtn_;
    std::unique_ptr<An1xButton> storeBtn_;
    std::unique_ptr<An1xButton> arpSeqBtn_;
    std::array<std::unique_ptr<An1xButton>, 10> paramUpBtns_;
    std::array<std::unique_ptr<An1xButton>, 10> paramDownBtns_;

    // Analog Unison Ensemble hardware module (between upper matrix/bezel and keybed)
    std::unique_ptr<An1xButton> unisonOnBtn_;
    std::unique_ptr<An1xButton> unisonModelBtn_;
    MenuClickGuardSlider unisonVoicesSlider_;
    MenuClickGuardSlider unisonDetuneSlider_;
    MenuClickGuardSlider unisonSpreadSlider_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> unisonVoicesAttach_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> unisonDetuneAttach_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> unisonSpreadAttach_;

    // Bottom-left authentic performance wing + 61-key synthesizer keybed
    RibbonControl ribbon_;
    WheelControl pitchWheel_{ "PITCH", true };
    WheelControl modWheel_{ "MODULATION", false };
    An1xKeyboard keyboard_;

    std::unique_ptr<juce::FileChooser> fileChooser_;
    juce::TooltipWindow tooltipWindow_{ this, 550 };
    juce::Image matteGrain_;
    juce::Image staticBackdrop_;
    float staticBackdropScale_ = 0.0f;

    juce::Rectangle<float> presetBarRect_;
    juce::Rectangle<float> scopeRect_;
    juce::Rectangle<float> voicesRect_;
    juce::Rectangle<float> meterRect_;
    juce::Rectangle<float> mdspStripRect_;
    std::array<juce::Rectangle<float>, 8> knobCardRects_;
    juce::Rectangle<float> schematicRect_;
    juce::Rectangle<float> unisonBoxRect_;
    bool unisonOn_ = false;
    int unisonModel_ = 1;
    int unisonVoices_ = 4;
    float unisonDetune_ = 14.0f;
    float unisonSpread_ = 75.0f;

    int lastMovedKnob_ = 4; // Default to VCF Cutoff (index 4 in kKnobLegends) for knob data graph
    int hoverSchematicStage_ = -1;
    bool hoverPresetBar_ = false;
    bool hoverMdspStrip_ = false;
    bool fxActive_ = true;
    bool previewOverride_ = false;
    bool hasSyncedOnce_ = false;
    bool shuttingDown_ = false;

    void buildMatteGrainTexture();
    void rebuildStaticBackdropIfNeeded(float scale);
    void openRomChooser();
    void openUnisonModelMenu();
    void openSceneActionsMenu(juce::Component* anchor);
    void openPerfComboMenu(An1xButton* anchor);
    void toggleMdspEffects();
    void applySnapshotToControls(float activeKnobNorm);
    void pulseHardwareSwitch(openan1x::AN1xBoard::SwitchId sw);
    void bindHardwareSwitch(std::unique_ptr<An1xButton>& btn,
                            openan1x::AN1xBoard::SwitchId sw);
    int getActiveKnobGroupIndex() const;
    bool snapshotDiffersForPaint(const OpenAN1xProcessor::UiSnapshot& a,
                                 const OpenAN1xProcessor::UiSnapshot& b) const;

    void drawTopStudioBar(juce::Graphics& g) const;
    void drawTopScope(juce::Graphics& g, juce::Rectangle<float> r) const;
    void drawTopVoiceDots(juce::Graphics& g, juce::Rectangle<float> r) const;
    void drawTopStereoMeters(juce::Graphics& g, juce::Rectangle<float> r) const;
    void drawMoldedBlueChassis(juce::Graphics& g) const;
    void drawLeftInlayAndKnobs(juce::Graphics& g, int activeGroup) const;
    void drawKnobCard(juce::Graphics& g, int knobIdx, juce::Rectangle<float> card, int activeGroup) const;
    void drawDisplayBezel(juce::Graphics& g) const;
    void drawMdspStrip(juce::Graphics& g, juce::Rectangle<float> strip) const;
    void drawKeypadAndPerfLegends(juce::Graphics& g) const;
    void drawAn1xGoldEmblem(juce::Graphics& g) const;
    void drawSignalSchematic(juce::Graphics& g, juce::Rectangle<float> r, int activeGroup) const;
    void drawAnalogUnisonModule(juce::Graphics& g) const;
    void drawParamGrid(juce::Graphics& g) const;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(An1xPanel)
};

} // namespace an1xui

class OpenAN1xEditor : public juce::AudioProcessorEditor,
                       public juce::FileDragAndDropTarget,
                       private juce::Timer {
public:
    static constexpr int kToolbarH = 28;
    static constexpr int kHoverH = 20;
    static constexpr int kWidth  = an1xui::An1xPanel::kWidth;
    static constexpr int kHeight = an1xui::An1xPanel::kHeight + kToolbarH + kHoverH;

    explicit OpenAN1xEditor(OpenAN1xProcessor& proc);
    ~OpenAN1xEditor() override;

    void paint(juce::Graphics& g) override;
    void paintOverChildren(juce::Graphics& g) override;
    void resized() override;

    struct DroppedFilePlan {
        juce::StringArray romFiles;
        juce::StringArray sysexFiles;
    };
    static DroppedFilePlan classifyDroppedFiles(const juce::StringArray& files);

    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void fileDragEnter(const juce::StringArray&, int, int) override { dragOver_ = true; repaint(); }
    void fileDragExit(const juce::StringArray&) override { dragOver_ = false; repaint(); }
    void filesDropped(const juce::StringArray& files, int, int) override;

    void syncFromProcessor();
    an1xui::An1xPanel& panel() { return panel_; }
    void setBrowserOverlayVisible(bool show);
    void setSettingsOverlayVisible(bool show);
    void toggleDeepEditorOverlay();
    bool keyPressed(const juce::KeyPress& key) override;

private:
    OpenAN1xProcessor& processor_;
    an1xui::An1xPanel panel_;
    std::unique_ptr<suite::SuiteToolbar> suiteToolbar_;
    suite::HoverInfoBar hoverBar_;
    std::unique_ptr<suite::PatchBrowserComponent> patchBrowser_;
    std::unique_ptr<suite::ExtendedSettingsDialog> settingsDialog_;
    std::unique_ptr<juce::Component> deepEditor_;
    std::unique_ptr<juce::FileChooser> fileChooser_;
    suite::UiTheme uiTheme_ = suite::UiTheme::Original;
    bool qwertyEnabled_ = false;
    bool showHoverBar_ = true;
    bool wasLearningHover_ = false;
    bool dragOver_ = false;
    bool auditionActive_ = false;
    uint64_t auditionGen_ = 0;

    void timerCallback() override;
    void applyUiPreferences(const suite::ExtendedSettings& s);
    void stopAuditionChord();
    void togglePatchBrowserOverlay();
    void toggleExtendedSettingsOverlay();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(OpenAN1xEditor)
};
