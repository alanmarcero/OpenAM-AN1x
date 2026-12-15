/* SPDX-License-Identifier: MPL-2.0 */
#include "An1xKeyboard.h"
#include "AN1xLook.h"
#include <algorithm>
#include <cmath>

namespace an1xui {

An1xKeyboard::An1xKeyboard(juce::MidiKeyboardState& state) : state_(state) {
    state_.addListener(this);
    setMouseCursor(juce::MouseCursor::PointingHandCursor);
    setOpaque(true);
}

An1xKeyboard::~An1xKeyboard() {
    cancelPendingUpdate();
    if (mouseDownNote_ >= 0) {
        state_.noteOff(1, mouseDownNote_, 0.0f);
        mouseDownNote_ = -1;
    }
    state_.removeListener(this);
}

bool An1xKeyboard::isBlackKey(int note) {
    const int pc = ((note % 12) + 12) % 12;
    return (pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10);
}

juce::Rectangle<float> An1xKeyboard::getKeyRect(int note) const {
    constexpr int kNumWhiteKeys = 36; // C2..C7 inclusive
    const float w = float(getWidth());
    const float h = float(getHeight());
    const float whiteW = w / float(kNumWhiteKeys);

    // Count white keys preceding `note` from kLowestNote (C2 = 36)
    const int rel = note - kLowestNote;
    const int oct = rel / 12;
    const int pc  = rel % 12;

    static constexpr int kWhiteIndexInOctave[12] = { 0, 0, 1, 1, 2, 3, 3, 4, 4, 5, 5, 6 };
    const int whiteIdx = oct * 7 + kWhiteIndexInOctave[pc];

    if (!isBlackKey(note)) {
        const float x0 = float(whiteIdx) * whiteW;
        const float x1 = float(whiteIdx + 1) * whiteW;
        return { x0, 0.0f, x1 - x0, h };
    }

    // Authentic Yamaha synth asymmetric black-key center offsets relative to boundary
    // Boundary between whiteIdx and whiteIdx+1 is at (whiteIdx + 1) * whiteW
    float shift = 0.0f;
    switch (pc) {
        case 1:  shift = -0.09f; break; // C#
        case 3:  shift = +0.09f; break; // D#
        case 6:  shift = -0.10f; break; // F#
        case 8:  shift =  0.00f; break; // G#
        case 10: shift = +0.10f; break; // A#
        default: break;
    }
    const float blackW = whiteW * 0.62f;
    const float blackH = h * 0.615f;
    const float cx = (float(whiteIdx) + 1.0f + shift) * whiteW;
    return { cx - blackW * 0.5f, 0.0f, blackW, blackH };
}

int An1xKeyboard::hitTestNote(juce::Point<float> p) const {
    if (!getLocalBounds().toFloat().contains(p)) return -1;
    // Black keys sit on top of white keys, test them first
    for (int n = kLowestNote; n <= kHighestNote; ++n) {
        if (isBlackKey(n) && getKeyRect(n).contains(p)) return n;
    }
    for (int n = kLowestNote; n <= kHighestNote; ++n) {
        if (!isBlackKey(n) && getKeyRect(n).contains(p)) return n;
    }
    return -1;
}

float An1xKeyboard::velocityFromY(float y, bool isBlack) const {
    const float maxH = isBlack ? (float(getHeight()) * 0.615f) : float(getHeight());
    const float norm = std::clamp(y / std::max(1.0f, maxH), 0.0f, 1.0f);
    return std::clamp(0.45f + norm * 0.52f, 0.45f, 0.98f);
}

void An1xKeyboard::paint(juce::Graphics& g) {
    const float w = float(getWidth());
    const float h = float(getHeight());

    // Deep keybed shadow trough behind keys
    g.fillAll(juce::Colour(0xFF070A10));

    // Pre-query note-on state across all MIDI channels so DAW notes + mouse clicks both illuminate
    std::array<bool, 128> noteDown{};
    for (int n = kLowestNote; n <= kHighestNote; ++n) {
        noteDown[size_t(n)] = state_.isNoteOnForChannels(0xFFFF, n);
    }

    // -------------------------------------------------------------------------
    // Pass 1: Sculpted 3D Ivory-Alabaster White Keys
    // -------------------------------------------------------------------------
    for (int n = kLowestNote; n <= kHighestNote; ++n) {
        if (isBlackKey(n)) continue;

        auto r = getKeyRect(n);
        const bool down  = noteDown[size_t(n)];
        const bool hover = (hoverNote_ == n && !down);

        // 0.5px gap each side creates crisp 1px dark inter-key channel
        auto k = r.withTrimmedLeft(0.5f).withTrimmedRight(0.5f).withTrimmedBottom(down ? 1.5f : 3.0f);
        const float lipH = down ? 4.5f : 7.5f;
        auto face = k.withTrimmedBottom(lipH);
        auto lip  = k.withTop(face.getBottom());

        // Top face gradient
        if (down) {
            juce::ColourGradient dg(juce::Colour(0xFFBBD8FA), face.getX(), face.getY(),
                                    juce::Colour(0xFFD7E9FF), face.getX(), face.getBottom(), false);
            dg.addColour(0.18, juce::Colour(0xFF9AC5F7));
            g.setGradientFill(dg);
        } else if (hover) {
            juce::ColourGradient hg(juce::Colour(0xFFF0F6FF), face.getX(), face.getY(),
                                    juce::Colour(0xFFE0ECFC), face.getX(), face.getBottom(), false);
            g.setGradientFill(hg);
        } else {
            juce::ColourGradient wg(juce::Colour(0xFFF3F6FB), face.getX(), face.getY(),
                                    juce::Colour(0xFFE4E9F2), face.getX(), face.getBottom(), false);
            wg.addColour(0.12, juce::Colour(0xFFFAFBFE));
            wg.addColour(0.75, juce::Colour(0xFFECEFF6));
            g.setGradientFill(wg);
        }
        g.fillRoundedRectangle(k, 2.5f);

        // Front 3D chamfered key apron/lip
        juce::ColourGradient lipGrad(
            down ? juce::Colour(0xFF6FA0DF) : juce::Colour(0xFFC2CBD9),
            lip.getX(), lip.getY(),
            down ? juce::Colour(0xFF3E6BB0) : juce::Colour(0xFF8C97AA),
            lip.getX(), lip.getBottom(), false);
        g.setGradientFill(lipGrad);
        g.fillRoundedRectangle(lip.expanded(0.0f, 0.5f), 2.0f);

        // Crisp specular nose edge between key face and front lip
        g.setColour(down ? juce::Colour(Palette::kAccentCyan).withAlpha(0.75f)
                         : juce::Colours::white.withAlpha(0.85f));
        g.drawHorizontalLine(int(face.getBottom()), face.getX() + 1.0f, face.getRight() - 1.0f);

        // Subtle left-side edge highlight so adjacent white keys catch studio light
        g.setColour(juce::Colours::white.withAlpha(down ? 0.25f : 0.65f));
        g.drawVerticalLine(int(k.getX() + 0.5f), k.getY() + 2.0f, face.getBottom() - 1.0f);

        // Luminous sapphire/cyan wash + depression side-wall shadows when pressed
        if (down) {
            juce::ColourGradient glow(juce::Colour(Palette::kAccentBlue).withAlpha(0.42f), face.getX(), face.getY(),
                                      juce::Colour(Palette::kAccentCyan).withAlpha(0.16f), face.getX(), face.getBottom(), false);
            g.setGradientFill(glow);
            g.fillRect(face);

            // Side-wall ambient shadows cast by unpressed neighboring white keys
            juce::ColourGradient leftSh(juce::Colours::black.withAlpha(0.26f), k.getX(), k.getCentreY(),
                                        juce::Colours::transparentBlack, k.getX() + 5.0f, k.getCentreY(), false);
            g.setGradientFill(leftSh);
            g.fillRect(k.withWidth(5.0f));

            juce::ColourGradient rightSh(juce::Colours::transparentBlack, k.getRight() - 5.0f, k.getCentreY(),
                                         juce::Colours::black.withAlpha(0.22f), k.getRight(), k.getCentreY(), false);
            g.setGradientFill(rightSh);
            g.fillRect(k.withLeft(k.getRight() - 5.0f));

            // Glowing electric-cyan indicator bar near bottom lip of pressed white key
            auto pill = juce::Rectangle<float>(face.getCentreX() - face.getWidth() * 0.28f,
                                               face.getBottom() - 5.8f,
                                               face.getWidth() * 0.56f, 2.8f);
            drawLedJewel(g, pill, juce::Colour(Palette::kAccentCyan), true, 0.95f);
        }

        // Subtle etched octave label cleanly above any pressed-key indicator pill
        if ((n % 12) == 0) {
            int octNum = (n / 12) - 1;
            g.setColour(down ? juce::Colour(0xFF0E2B57) : juce::Colour(0xFF758298));
            g.setFont(juce::FontOptions(8.4f, juce::Font::bold));
            g.drawText("C" + juce::String(octNum),
                       int(face.getX()), int(face.getBottom() - 21.0f),
                       int(face.getWidth()), 11, juce::Justification::centred);
        }
    }

    // Continuous recessed ambient shadow cast across top of all white keys by crimson felt rail
    {
        juce::ColourGradient topShadow(juce::Colours::black.withAlpha(0.46f), 0.0f, 0.0f,
                                       juce::Colours::transparentBlack, 0.0f, 13.0f, false);
        g.setGradientFill(topShadow);
        g.fillRect(0.0f, 0.0f, w, 13.0f);
    }

    // -------------------------------------------------------------------------
    // Pass 2: Sculpted 3D Glossy Ebony Black Keys
    // -------------------------------------------------------------------------
    for (int n = kLowestNote; n <= kHighestNote; ++n) {
        if (!isBlackKey(n)) continue;

        auto r = getKeyRect(n);
        const bool down  = noteDown[size_t(n)];
        const bool hover = (hoverNote_ == n && !down);

        // Realistic soft cast drop-shadow onto white keys to right & bottom
        const float shOffX = down ? 1.5f : 3.2f;
        const float shOffY = down ? 2.0f : 4.5f;
        g.setColour(juce::Colours::black.withAlpha(down ? 0.30f : 0.36f));
        g.fillRoundedRectangle(r.translated(shOffX, shOffY), 3.0f);
        g.setColour(juce::Colours::black.withAlpha(0.22f));
        g.fillRoundedRectangle(r.translated(shOffX * 0.5f, shOffY * 0.5f), 2.5f);

        auto bk = down ? r.translated(0.0f, 1.5f) : r;

        // Outer molded ebony skirt (chamfered flanks)
        juce::ColourGradient outerGrad(juce::Colour(0xFF232935), bk.getX(), bk.getY(),
                                       juce::Colour(0xFF0A0D13), bk.getX(), bk.getBottom(), false);
        g.setGradientFill(outerGrad);
        g.fillRoundedRectangle(bk, 2.8f);

        // Angled glossy front nose ramp catching studio overhead light
        const float rampH = down ? 7.5f : 10.5f;
        auto ramp = bk.reduced(1.5f, 1.0f).removeFromBottom(rampH);
        juce::ColourGradient rampGrad(
            down ? juce::Colour(0xFF3378D8) : juce::Colour(0xFF424C60),
            ramp.getX(), ramp.getY(),
            down ? juce::Colour(0xFF14356B) : juce::Colour(0xFF11151E),
            ramp.getX(), ramp.getBottom(), false);
        g.setGradientFill(rampGrad);
        g.fillRoundedRectangle(ramp, 2.0f);

        // Raised tapered top playing surface
        auto topCap = bk.reduced(2.4f, 0.0f).withTrimmedTop(1.0f).withTrimmedBottom(rampH + 0.5f);
        juce::ColourGradient topGrad(
            down  ? juce::Colour(0xFF284878) : (hover ? juce::Colour(0xFF3C4659) : juce::Colour(0xFF333B4B)),
            topCap.getX(), topCap.getY(),
            down  ? juce::Colour(0xFF14243D) : juce::Colour(0xFF161B24),
            topCap.getX(), topCap.getBottom(), false);
        g.setGradientFill(topGrad);
        g.fillRoundedRectangle(topCap, 1.8f);

        // Crisp left specular ridge & front bevel highlight
        g.setColour(juce::Colours::white.withAlpha(down ? 0.22f : 0.16f));
        g.drawVerticalLine(int(topCap.getX() + 0.5f), topCap.getY() + 2.0f, topCap.getBottom() - 2.0f);
        g.setColour(down ? juce::Colour(Palette::kAccentCyan).withAlpha(0.88f)
                         : juce::Colours::white.withAlpha(0.24f));
        g.drawHorizontalLine(int(topCap.getBottom()), topCap.getX() + 1.0f, topCap.getRight() - 1.0f);

        // Active glowing cyan accent bar on pressed black key
        if (down) {
            auto led = juce::Rectangle<float>(topCap.getCentreX() - topCap.getWidth() * 0.30f,
                                              topCap.getBottom() - 6.0f,
                                              topCap.getWidth() * 0.60f, 2.8f);
            drawLedJewel(g, led, juce::Colour(Palette::kAccentCyan), true, 0.95f);
        }

        // Sharp outer border definition
        g.setColour(juce::Colours::black.withAlpha(0.75f));
        g.drawRoundedRectangle(bk, 2.8f, 0.85f);
    }

    // Bottom subtle frame lip underneath entire keybed
    g.setColour(juce::Colours::black.withAlpha(0.55f));
    g.drawHorizontalLine(int(h - 1.0f), 0.0f, w);
}

void An1xKeyboard::mouseDown(const juce::MouseEvent& e) {
    const int n = hitTestNote(e.position);
    if (n >= 0) {
        mouseDownNote_ = n;
        state_.noteOn(1, n, velocityFromY(e.position.y, isBlackKey(n)));
        repaint();
    }
}

void An1xKeyboard::mouseDrag(const juce::MouseEvent& e) {
    const int n = hitTestNote(e.position);
    if (n != mouseDownNote_) {
        if (mouseDownNote_ >= 0) state_.noteOff(1, mouseDownNote_, 0.0f);
        mouseDownNote_ = n;
        if (mouseDownNote_ >= 0) {
            state_.noteOn(1, mouseDownNote_, velocityFromY(e.position.y, isBlackKey(mouseDownNote_)));
        }
        repaint();
    }
}

void An1xKeyboard::mouseUp(const juce::MouseEvent&) {
    if (mouseDownNote_ >= 0) {
        state_.noteOff(1, mouseDownNote_, 0.0f);
        mouseDownNote_ = -1;
        repaint();
    }
}

void An1xKeyboard::mouseMove(const juce::MouseEvent& e) {
    const int n = hitTestNote(e.position);
    if (n != hoverNote_) {
        hoverNote_ = n;
        repaint();
    }
}

void An1xKeyboard::mouseExit(const juce::MouseEvent&) {
    if (hoverNote_ != -1) {
        hoverNote_ = -1;
        repaint();
    }
}

void An1xKeyboard::handleNoteOn(juce::MidiKeyboardState*, int, int, float) {
    triggerAsyncUpdate();
}

void An1xKeyboard::handleNoteOff(juce::MidiKeyboardState*, int, int, float) {
    triggerAsyncUpdate();
}

void An1xKeyboard::handleAsyncUpdate() {
    repaint();
}

} // namespace an1xui
