/* SPDX-License-Identifier: MPL-2.0 */
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <cstdint>
#include <functional>

namespace an1xui {

// Authentic 1997 Yamaha AN1x Transreflective Sage-Green 10+5 Custom HD44780 LCD
// paired with a compact dark-glass YSS233 MDSP FX summary strip directly underneath.
class AN1xLcdView : public juce::Component, public juce::SettableTooltipClient {
public:
    struct State {
        juce::String text = "LOAD AN1x ROM  ";
        std::array<std::array<uint8_t, 8>, 8> cgram{};
        bool displayOn = false;
        bool romLoaded = false;
        bool scene1    = true;
        bool scene2    = false;
        bool dualVop3  = true;
        bool fxActive  = true;
        int  voiceNum  = 0;
        float activeKnobNorm = 0.5f;
        juce::String toast;

        uint8_t variType = 0;
        uint8_t variWet  = 0;
        uint8_t delayLvl = 0;
        uint8_t revLvl   = 0;
    };

    AN1xLcdView();

    void setState(const State& s);

    std::function<void()> onClick;

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseEnter(const juce::MouseEvent&) override { hovered_ = true; repaint(); }
    void mouseExit(const juce::MouseEvent&) override  { hovered_ = false; repaint(); }

private:
    State state_;
    bool hovered_ = false;

    static const char* getVariationFxName(uint8_t variType);
    void drawDotChar(juce::Graphics& g, float x, float y, float cellW, float cellH, char ch) const;
    void drawLcdGlass(juce::Graphics& g, juce::Rectangle<float> frame) const;
    void drawMdspStrip(juce::Graphics& g, juce::Rectangle<float> strip) const;
};

} // namespace an1xui
