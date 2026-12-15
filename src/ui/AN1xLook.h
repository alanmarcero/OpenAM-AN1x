/* SPDX-License-Identifier: MPL-2.0 */
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>

namespace an1xui {

struct Palette {
    // Signature 1997 Yamaha AN1x Metallic Electric-Cobalt Brushed Aluminum
    static constexpr uint32_t kCobaltHi     = 0xFF1F539E;
    static constexpr uint32_t kCobaltMid    = 0xFF163D7A;
    static constexpr uint32_t kCobaltDeep   = 0xFF0E2753;
    static constexpr uint32_t kCobaltShadow = 0xFF091B3A;

    // Anodized Graphite Cheek & Visor Tones
    static constexpr uint32_t kCheekTop     = 0xFF232832;
    static constexpr uint32_t kCheekMid     = 0xFF151921;
    static constexpr uint32_t kCheekBot     = 0xFF0C0F15;
    static constexpr uint32_t kHeaderTop    = 0xFF171C26;
    static constexpr uint32_t kHeaderBot    = 0xFF0D1119;
    static constexpr uint32_t kGlassBg      = 0xFF080C14;

    // Silkscreen Legends & Technical Lines
    static constexpr uint32_t kSilkBright   = 0xFFF2F6FD;
    static constexpr uint32_t kSilkMuted    = 0xFF9FB8DE;
    static constexpr uint32_t kSilkRule     = 0x45B7D2FA;
    static constexpr uint32_t kChromeLight  = 0xFFDCE6F5;
    static constexpr uint32_t kChromeDark   = 0xFF6A7D9B;

    // Illuminated Hardware Accents & LED Jewels
    static constexpr uint32_t kAccentCyan   = 0xFF4FD0FF;
    static constexpr uint32_t kAccentBlue   = 0xFF2A75E8;
    static constexpr uint32_t kAccentAmber  = 0xFFFFBA4A;
    static constexpr uint32_t kLedRed       = 0xFFFF3644;
    static constexpr uint32_t kLedGreen     = 0xFF42EB7D;

    // Transreflective Backlit Lime-Chartreuse Yamaha AN1x LCD
    static constexpr uint32_t kLcdGlowCtr   = 0xFFC5EE62;
    static constexpr uint32_t kLcdGlowEdge  = 0xFF8BB731;
    static constexpr uint32_t kLcdPixelOn   = 0xFF152909;
    static constexpr uint32_t kLcdPixelShad = 0x35152909;
    static constexpr uint32_t kLcdPixelOff  = 0x151B300C;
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

// Sculpted tactile Yamaha AN1x hardware button with recessed key-well and physical LED jewel
class An1xButton : public juce::Component, public juce::SettableTooltipClient {
public:
    enum class Style { DarkKey, GroupKey, SceneKey, KeypadKey, AccentKey, UtilitySwitch };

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

// Sculpted 3D Pitch Bend (spring-return) or Modulation Wheel in deep recessed bay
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
    float value_ = 0.0f;
    float dragStartVal_ = 0.0f;
    float dragStartY_ = 0.0f;
};

// Authentic Yamaha AN1x X/Z Capacitive Ribbon Controller touch strip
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

// Utility helper to draw realistic recessed Torx chassis mounting screws
void drawChassisScrew(juce::Graphics& g, float cx, float cy, float radius);

// Utility helper to draw a multi-layer physical glowing LED jewel
void drawLedJewel(juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col, bool lit, float intensity = 1.0f);

} // namespace an1xui
