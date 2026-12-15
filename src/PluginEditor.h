/* SPDX-License-Identifier: MPL-2.0 */
#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"
#include "ui/AN1xLcdView.h"
#include "ui/AN1xLook.h"
#include "ui/An1xKeyboard.h"

#include <array>
#include <memory>

class OpenAN1xEditor : public juce::AudioProcessorEditor,
                       public juce::FileDragAndDropTarget,
                       private juce::Timer {
public:
    static constexpr int kWidth  = 1240;
    static constexpr int kHeight = 600;

    explicit OpenAN1xEditor(OpenAN1xProcessor& proc);
    ~OpenAN1xEditor() override;

    void paint(juce::Graphics& g) override;
    void resized() override;

    // Drag-and-drop for .bin / .zip AN1x ROMs and .syx banks
    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void fileDragEnter(const juce::StringArray&, int, int) override { dragOver_ = true; repaint(); }
    void fileDragExit(const juce::StringArray&) override { dragOver_ = false; repaint(); }
    void filesDropped(const juce::StringArray& files, int, int) override;

    // Force immediate UI sync from processor (used by headless snapshot tool)
    void syncFromProcessor();

private:
    OpenAN1xProcessor& processor_;
    OpenAN1xProcessor::UiSnapshot snap_;
    an1xui::AN1xLookAndFeel lookAndFeel_;
    an1xui::AN1xLcdView lcdView_;

    // Top studio bar utilities & Master Volume
    std::unique_ptr<an1xui::An1xButton> loadRomBtn_;
    std::unique_ptr<an1xui::An1xButton> factoryBtn_;
    std::unique_ptr<an1xui::An1xButton> diagBtn_;
    std::unique_ptr<an1xui::An1xButton> chordBtn_;
    std::unique_ptr<an1xui::An1xButton> fxToggleBtn_;
    std::unique_ptr<an1xui::An1xButton> panicBtn_;
    juce::Slider masterSlider_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> masterAttach_;

    // Left Performance Wing
    an1xui::WheelControl pitchWheel_{ "PITCH", true };
    an1xui::WheelControl modWheel_{ "MOD", false };
    an1xui::RibbonControl ribbon_;

    // Center-Left Control Matrix: 8 3D Knurled Knobs + 8 Group Selector Keys
    std::array<juce::Slider, 8> knobs_;
    std::array<std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>, 8> knobAttachments_;
    std::array<std::unique_ptr<an1xui::An1xButton>, 8> groupBtns_;

    // Center-Right Scene & Performance Deck
    std::unique_ptr<an1xui::An1xButton> scene1Btn_;
    std::unique_ptr<an1xui::An1xButton> scene2Btn_;
    std::unique_ptr<an1xui::An1xButton> layerBtn_;
    std::unique_ptr<an1xui::An1xButton> portaBtn_;
    std::unique_ptr<an1xui::An1xButton> arpSeqBtn_;
    std::unique_ptr<an1xui::An1xButton> storeBtn_;
    std::unique_ptr<an1xui::An1xButton> browserBtn_;

    // Right Wing: 4x3 Numeric Keypad + Voice Step Keys
    std::array<std::unique_ptr<an1xui::An1xButton>, 12> keypadBtns_;
    std::unique_ptr<an1xui::An1xButton> prevVoiceBtn_;
    std::unique_ptr<an1xui::An1xButton> nextVoiceBtn_;

    // Bottom Photorealistic 3D 61-Key Keyboard
    an1xui::An1xKeyboard keyboard_;

    std::unique_ptr<juce::FileChooser> fileChooser_;
    juce::TooltipWindow tooltipWindow_{ this, 550 };

    // Cached layout rectangles for silkscreen & hardware plates
    std::array<juce::Rectangle<float>, 8> knobLabelRects_;
    std::array<juce::Rectangle<float>, 8> knobValueRects_;
    juce::Rectangle<float> signalFlowRect_;
    juce::Rectangle<float> fxStripRect_;
    juce::Rectangle<float> voiceBadgeRect_;
    juce::Rectangle<float> specPlateRect_;

    bool dragOver_ = false;

    void timerCallback() override;
    void openRomChooser();
    void openPatchBrowser();
    void bindHardwareSwitch(std::unique_ptr<an1xui::An1xButton>& btn,
                            openan1x::AN1xBoard::SwitchId sw);

    int getActiveKnobGroupIndex() const;
    static const char* getKnobGroupTitle(int groupIdx);
    static const char* getKnobParamLabel(int groupIdx, int knobIdx);
    static const char* getVariationFxName(uint8_t variType);

    void drawTopStudioBar(juce::Graphics& g) const;
    void drawSideCheeks(juce::Graphics& g) const;
    void drawCobaltFaceplate(juce::Graphics& g) const;
    void drawLeftBrandEmblem(juce::Graphics& g) const;
    void drawSignalFlowDiagram(juce::Graphics& g, juce::Rectangle<float> r, int activeGroup) const;
    void drawFxStatusStrip(juce::Graphics& g, juce::Rectangle<float> r) const;
    void drawVoiceNumberBadge(juce::Graphics& g, juce::Rectangle<float> r) const;
    void drawHardwareSpecPlate(juce::Graphics& g, juce::Rectangle<float> r) const;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(OpenAN1xEditor)
};
