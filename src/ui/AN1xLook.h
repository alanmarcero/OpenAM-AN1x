/* SPDX-License-Identifier: MPL-2.0 */
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <functional>

namespace an1xui {

struct Palette {
    // 1997 AN1x matte metallic slate-indigo molded chassis
    static constexpr uint32_t kChassisHi     = 0xFF34507F;
    static constexpr uint32_t kChassisMid    = 0xFF28406A;
    static constexpr uint32_t kChassisDeep   = 0xFF1D3155;
    static constexpr uint32_t kChassisEdge   = 0xFF12203A;
    static constexpr uint32_t kInlayBg       = 0xFF4D607D;
    static constexpr uint32_t kInlayBorder   = 0xFF384A67;
    static constexpr uint32_t kSceneBg       = 0xFF273C61;

    // Iconic AN1x 4-color horizontal matrix bands
    static constexpr uint32_t kBandSyncBlue  = 0xFF2B4678;
    static constexpr uint32_t kBandDark      = 0xFF141A24;
    static constexpr uint32_t kBandBlue      = 0xFF3A5B99;
    static constexpr uint32_t kBandTeal      = 0xFF28B795;
    static constexpr uint32_t kBandWhite     = 0xFFE6EAEF;
    static constexpr uint32_t kBandGold      = 0xFFC5A664;
    static constexpr uint32_t kLogoGoldHi    = 0xFFE3CA91;
    static constexpr uint32_t kLogoGoldLo    = 0xFFB89452;

    // Top studio bar & matte-black recessed bezels
    static constexpr uint32_t kBarTop        = 0xFF1D212A;
    static constexpr uint32_t kBarBot        = 0xFF11141B;
    static constexpr uint32_t kBezelBlack    = 0xFF101318;
    static constexpr uint32_t kBezelRim      = 0xFF29313E;
    static constexpr uint32_t kGlassDark     = 0xFF070A0F;

    // Silkscreen typography & rules
    static constexpr uint32_t kSilkWhite     = 0xFFF2F5FA;
    static constexpr uint32_t kSilkMuted     = 0xFFAEC0DB;
    static constexpr uint32_t kSilkDark      = 0xFF101C24;

    // Hardware LEDs & telemetry accents
    static constexpr uint32_t kLedRed        = 0xFFFF2B38;
    static constexpr uint32_t kLedGreen      = 0xFF43DB78;
    static constexpr uint32_t kLedTeal       = 0xFF32D1A6;
    static constexpr uint32_t kLedAmber      = 0xFFF3B14B;

    // Transreflective backlit sage-green AN1x LCD
    static constexpr uint32_t kLcdCtr         = 0xFFB8CFA2;
    static constexpr uint32_t kLcdEdge        = 0xFF8AA379;
    static constexpr uint32_t kLcdStandbyCtr  = 0xFF778A6E;
    static constexpr uint32_t kLcdStandbyEdge = 0xFF5A6C53;
    static constexpr uint32_t kLcdInk         = 0xFF1A2916;
    static constexpr uint32_t kLcdShadow      = 0x2E142110;
    static constexpr uint32_t kLcdGhost       = 0x151A2815;
};

juce::Font fontCondensed(float heightPx);
juce::Font fontSemiCondensed(float heightPx);

// Draw a round physical crimson/green/amber panel LED with soft halo
void drawRoundLed(juce::Graphics& g, float cx, float cy, float radius,
                  juce::Colour col, bool lit, float intensity = 1.0f);

// Draw a sculpted 1997 AN1x matte-black tapered pointer knob
void drawAn1xKnob(juce::Graphics& g, juce::Rectangle<float> bounds,
                  float angleRad, bool highlighted, bool drawTicks);

class AN1xLookAndFeel : public juce::LookAndFeel_V4 {
public:
    AN1xLookAndFeel();

    void drawRotarySlider(juce::Graphics& g, int x, int y, int width, int height,
                          float sliderPosProportional, float rotaryStartAngle,
                          float rotaryEndAngle, juce::Slider& slider) override;

    void drawPopupMenuBackground(juce::Graphics& g, int width, int height) override;
    void drawPopupMenuItem(juce::Graphics& g, const juce::Rectangle<int>& area,
                           bool isSeparator, bool isActive, bool isHighlighted,
                           bool isTicked, bool hasSubMenu, const juce::String& text,
                           const juce::String& shortcutKeyText, const juce::Drawable* icon,
                           const juce::Colour* textColourToUse) override;
};

// Authentic AN1x tactile hardware button
class An1xButton : public juce::Component, public juce::SettableTooltipClient {
public:
    enum class Style {
        UtilitySwitch,
        ScalePill,
        NavArrow,
        ScenePill,
        CtrlPill,
        GroupTile,
        KeypadPill,
        PerfPill,
        PerfPillSilver
    };

    An1xButton(const juce::String& label, Style style = Style::PerfPill);
    ~An1xButton() override;

    void setLabel(const juce::String& text);
    void setTileColour(juce::Colour bg, juce::Colour ink) { tileBg_ = bg; tileInk_ = ink; repaint(); }
    void setLedLit(bool lit);
    void setActive(bool active);
    void setPromptHighlight(bool prompt);
    void setHoldable(bool holdable) noexcept { holdable_ = holdable; }
    void setLatched(bool latched, bool notify = true);
    bool isLatched() const noexcept { return latched_; }
    bool isLedLit() const { return ledLit_; }

    std::function<void(bool pressed)> onStateChange;
    std::function<void()> onClick;
    std::function<void()> onRightClick;

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseEnter(const juce::MouseEvent&) override { hovered_ = true; repaint(); }
    void mouseExit(const juce::MouseEvent&) override  { hovered_ = false; repaint(); }

private:
    juce::String label_;
    Style style_;
    juce::Colour tileBg_{ Palette::kBandDark };
    juce::Colour tileInk_{ Palette::kSilkWhite };
    bool ledLit_   = false;
    bool active_   = false;
    bool prompt_   = false;
    bool holdable_ = false;
    bool latched_  = false;
    bool pressed_  = false;
    bool hovered_  = false;
};

// Authentic 6-position AN1x teardrop Edit Rotary selector with clickable menu rows
class EditRotaryControl : public juce::Component, public juce::SettableTooltipClient {
public:
    EditRotaryControl();

    void setSelectedIndex(int idx, bool notify = false);
    int getSelectedIndex() const { return selectedIndex_; }
    void setScrollWheelEnabled(bool enabled) noexcept { scrollWheelEnabled_ = enabled; }

    std::function<void(int idx0to5)> onSelect;

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent&) override { hoverIndex_ = -1; repaint(); }
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& wheel) override;

private:
    int selectedIndex_ = 0;
    int hoverIndex_    = -1;
    bool scrollWheelEnabled_ = true;

    juce::Rectangle<float> getDialRect() const;
    juce::Rectangle<float> getRowRect(int idx) const;
    int hitTestRow(juce::Point<float> p) const;
};

// Authentic 1997 AN1x recessed ribbed cylindrical Pitch Bend / Modulation Wheel
class WheelControl : public juce::Component, public juce::SettableTooltipClient {
public:
    WheelControl(const juce::String& name, bool springReturn);
    ~WheelControl() override;

    void setValue(float v, bool notify = false);
    float getValue() const { return value_; }
    void setScrollWheelEnabled(bool enabled) noexcept { scrollWheelEnabled_ = enabled; }
    bool isDragging() const noexcept { return dragging_; }
    void releaseDrag();

    std::function<void(float)> onChange;
    std::function<void()> onRightClick;
    std::function<void()> onDoubleClickReset;

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseDoubleClick(const juce::MouseEvent&) override;
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& wheel) override;

private:
    juce::String name_;
    bool springReturn_ = false;
    bool scrollWheelEnabled_ = true;
    bool dragging_ = false;
    float value_ = 0.0f;
    float dragStartVal_ = 0.0f;
    float dragStartY_ = 0.0f;
};

// Authentic AN1x horizontal recessed matte-black X/Z Ribbon Controller
class RibbonControl : public juce::Component, public juce::SettableTooltipClient {
public:
    RibbonControl();
    ~RibbonControl() override;

    void setState(float x0to1, float z0to1, bool touched);
    bool isTouched() const noexcept { return touched_; }
    void releaseTouch();

    std::function<void(float x0to1, float z0to1, bool touched)> onTouch;
    std::function<void()> onRightClick;

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;

private:
    bool touched_ = false;
    float xPos_ = 0.5f;
    float zPos_ = 0.0f;

    juce::Rectangle<float> getStripRect() const;
    void updateFromMouse(const juce::MouseEvent& e);
};

} // namespace an1xui
