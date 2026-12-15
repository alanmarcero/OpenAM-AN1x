/* SPDX-License-Identifier: MPL-2.0 */
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>

namespace an1xui {

struct Palette {
    static constexpr uint32_t kCobaltTop    = 0xFF1A4385;
    static constexpr uint32_t kCobaltMid    = 0xFF14356B;
    static constexpr uint32_t kCobaltBot    = 0xFF0E264F;
    static constexpr uint32_t kPanelInset   = 0xFF102850;
    static constexpr uint32_t kChassisDark  = 0xFF0D1119;
    static constexpr uint32_t kHeaderBg     = 0xFF0B1321;
    static constexpr uint32_t kBezelDark    = 0xFF0B0E14;
    static constexpr uint32_t kSilkWhite    = 0xFFEAF1FC;
    static constexpr uint32_t kSilkSub      = 0xFF9EB7DC;
    static constexpr uint32_t kSilkLine     = 0x55A7C2EB;
    static constexpr uint32_t kAccentCyan   = 0xFF4FC8FF;
    static constexpr uint32_t kAccentAmber  = 0xFFFFBA49;
    static constexpr uint32_t kLedRed       = 0xFFFF3642;
    static constexpr uint32_t kLedGreen     = 0xFF49E87A;
    static constexpr uint32_t kLcdBackLight = 0xFFB8DF58;
    static constexpr uint32_t kLcdBackEdge  = 0xFF8CB634;
    static constexpr uint32_t kLcdPixelOn   = 0xFF1A2E0E;
    static constexpr uint32_t kLcdPixelOff  = 0x161E3410;
};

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

// Tactile Yamaha AN1x hardware front-panel button with optional live firmware LED
class An1xButton : public juce::Component, public juce::SettableTooltipClient {
public:
    enum class Style { DarkKey, GroupKey, SceneKey, KeypadKey, AccentKey, UtilityPill };

    An1xButton(const juce::String& label, Style style = Style::DarkKey, bool hasLed = false);

    void setLabel(const juce::String& text) { label_ = text; repaint(); }
    void setSubLabel(const juce::String& text) { subLabel_ = text; repaint(); }
    void setLedLit(bool lit);
    void setLedColour(juce::Colour c) { ledColour_ = c; repaint(); }
    void setActive(bool active);
    bool isLedLit() const { return ledLit_; }

    std::function<void(bool pressed)> onStateChange;
    std::function<void()> onClick;

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseEnter(const juce::MouseEvent&) override { hovered_ = true; repaint(); }
    void mouseExit(const juce::MouseEvent&) override  { hovered_ = false; repaint(); }

private:
    juce::String label_;
    juce::String subLabel_;
    Style style_;
    bool hasLed_   = false;
    bool ledLit_   = false;
    bool active_   = false;
    bool pressed_  = false;
    bool hovered_  = false;
    juce::Colour ledColour_{ Palette::kLedRed };
};

// Recessed Pitch Bend (spring-return) or Modulation Wheel
class WheelControl : public juce::Component {
public:
    WheelControl(const juce::String& name, bool springReturn);

    void setValue(float v, bool notify = false);
    float getValue() const { return value_; }

    std::function<void(float)> onChange;

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseDoubleClick(const juce::MouseEvent&) override;

private:
    juce::String name_;
    bool springReturn_ = false;
    float value_ = 0.0f; // -1..+1 for springReturn, 0..1 otherwise
    float dragStartVal_ = 0.0f;
    float dragStartY_ = 0.0f;
};

// Yamaha AN1x Capacitive X/Z Ribbon Controller touch strip
class RibbonControl : public juce::Component {
public:
    RibbonControl();

    std::function<void(float x0to1, float z0to1, bool touched)> onTouch;

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent&) override;

private:
    bool touched_ = false;
    float xPos_ = 0.5f;
    float zPos_ = 0.0f;

    void updateFromMouse(const juce::MouseEvent& e);
};

} // namespace an1xui
