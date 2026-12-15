/* SPDX-License-Identifier: MPL-2.0 */
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <cstdint>
#include <functional>

namespace an1xui {

// Unified Glossy Smoked-Acrylic Yamaha AN1x Instrument Visor:
//  - Top: Authentic transreflective backlit lime-chartreuse 15-char HD44780 LCD with pixel glass shadow
//  - Bottom-Left: Live phosphor Dual-VOP3 audio waveform oscilloscope (triggered real hardware output)
//  - Bottom-Right: Live 10-voice Dual-VOP3 jewel LEDs + 16-segment stereo L/R studio meters
class AN1xLcdView : public juce::Component, public juce::SettableTooltipClient {
public:
    static constexpr int kScopeSize = 256;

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

        float peakL = 0.0f;
        float peakR = 0.0f;
        std::array<float, 10> voiceLevels{};
        std::array<float, kScopeSize> scope{};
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
    void drawScope(juce::Graphics& g, juce::Rectangle<float> r) const;
    void drawTelemetry(juce::Graphics& g, juce::Rectangle<float> r) const;
};

} // namespace an1xui
