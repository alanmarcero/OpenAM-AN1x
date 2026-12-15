/* SPDX-License-Identifier: MPL-2.0 */
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <cstdint>
#include <functional>

namespace an1xui {

// Authentic Yamaha AN1x Custom Backlit Lime-Green 15-Char Dot-Matrix + Icon LCD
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
        juce::String toast;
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

    void drawDotChar(juce::Graphics& g, float x, float y, float cellW, float cellH, char ch) const;
};

} // namespace an1xui
