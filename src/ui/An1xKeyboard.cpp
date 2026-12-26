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
    constexpr int kNumWhiteKeys = 36; // C1..C6 inclusive
    const float w = float(getWidth());
    const float h = float(getHeight());
    const float whiteW = w / float(kNumWhiteKeys);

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

    // Authentic synth asymmetric black-key center offsets
    float shift = 0.0f;
    switch (pc) {
        case 1:  shift = -0.09f; break;
        case 3:  shift =  0.09f; break;
        case 6:  shift = -0.10f; break;
        case 8:  shift =  0.00f; break;
        case 10: shift =  0.10f; break;
        default: break;
    }
    const float blackW = whiteW * 0.62f;
    const float blackH = h * 0.61f;
    const float cx = (float(whiteIdx) + 1.0f + shift) * whiteW;
    return { cx - blackW * 0.5f, 0.0f, blackW, blackH };
}

int An1xKeyboard::hitTestNote(juce::Point<float> p) const {
    if (!getLocalBounds().toFloat().contains(p)) return -1;
    for (int n = kLowestNote; n <= kHighestNote; ++n) {
        if (isBlackKey(n) && getKeyRect(n).contains(p)) return n;
    }
    for (int n = kLowestNote; n <= kHighestNote; ++n) {
        if (!isBlackKey(n) && getKeyRect(n).contains(p)) return n;
    }
    return -1;
}

float An1xKeyboard::velocityFromY(float y, bool isBlack) const {
    const float maxH = isBlack ? (float(getHeight()) * 0.61f) : float(getHeight());
    const float norm = std::clamp(y / std::max(1.0f, maxH), 0.0f, 1.0f);
    return std::clamp(0.45f + norm * 0.52f, 0.45f, 0.98f);
}

void An1xKeyboard::paint(juce::Graphics& g) {
    const float w = float(getWidth());
    const float h = float(getHeight());

    // Deep recessed dark keybed shadow cavity
    g.fillAll(juce::Colour(0xFF070A10));

    std::array<bool, 128> noteDown{};
    for (int n = kLowestNote; n <= kHighestNote; ++n) {
        noteDown[size_t(n)] = state_.isNoteOnForChannels(0xFFFF, n);
    }

    // Pass 1: Authentic warm ivory-white keys
    for (int n = kLowestNote; n <= kHighestNote; ++n) {
        if (isBlackKey(n)) continue;

        const auto r = getKeyRect(n);
        const bool down  = noteDown[size_t(n)];
        const bool hover = (hoverNote_ == n && !down);

        const auto k = r.withTrimmedLeft(0.55f).withTrimmedRight(0.55f)
                        .withTrimmedBottom(down ? 1.0f : 3.5f);
        const float lipH = down ? 5.0f : 9.0f;
        const auto face = k.withTrimmedBottom(lipH);
        const auto lip  = k.withTop(face.getBottom());

        juce::ColourGradient keyGrad(juce::Colour(0xFFF4F4EF), face.getX(), face.getY(),
                                     juce::Colour(0xFFE7E7E0), face.getX(), face.getBottom(), false);
        keyGrad.addColour(0.14, juce::Colour(0xFFFAF9F5));
        keyGrad.addColour(0.76, juce::Colour(0xFFEEEEEC));
        if (hover) {
            keyGrad = juce::ColourGradient(juce::Colour(0xFFF6F9FC), face.getX(), face.getY(),
                                           juce::Colour(0xFFE7EFF7), face.getX(), face.getBottom(), false);
        }
        if (down) {
            keyGrad = juce::ColourGradient(juce::Colour(0xFFC8E9E0), face.getX(), face.getY(),
                                           juce::Colour(0xFFDFEFEA), face.getX(), face.getBottom(), false);
            keyGrad.addColour(0.22, juce::Colour(0xFFADDCD0));
        }
        g.setGradientFill(keyGrad);
        g.fillRoundedRectangle(k, 2.2f);

        // Front 3D chamfered key apron
        juce::ColourGradient lipGrad(
            down ? juce::Colour(0xFF68B6A4) : juce::Colour(0xFFC8C8C0),
            lip.getX(), lip.getY(),
            down ? juce::Colour(0xFF347669) : juce::Colour(0xFF969891),
            lip.getX(), lip.getBottom(), false);
        g.setGradientFill(lipGrad);
        g.fillRoundedRectangle(lip.expanded(0.0f, 0.5f), 1.8f);

        // Crisp nose specular line between playing surface and front apron
        g.setColour(down ? juce::Colour(Palette::kBandTeal).withAlpha(0.75f)
                         : juce::Colours::white.withAlpha(0.88f));
        g.drawHorizontalLine(int(face.getBottom()), face.getX() + 1.0f, face.getRight() - 1.0f);

        // Subtle left-side edge highlight
        g.setColour(juce::Colours::white.withAlpha(down ? 0.25f : 0.65f));
        g.drawVerticalLine(int(k.getX() + 0.5f), k.getY() + 2.0f, face.getBottom() - 1.0f);

        if (down) {
            // Side-wall shadows cast by unpressed neighboring white keys
            juce::ColourGradient leftSh(juce::Colours::black.withAlpha(0.28f), k.getX(), k.getCentreY(),
                                        juce::Colours::transparentBlack, k.getX() + 5.0f, k.getCentreY(), false);
            g.setGradientFill(leftSh);
            g.fillRect(k.withWidth(5.0f));

            juce::ColourGradient rightSh(juce::Colours::transparentBlack, k.getRight() - 5.0f, k.getCentreY(),
                                         juce::Colours::black.withAlpha(0.22f), k.getRight(), k.getCentreY(), false);
            g.setGradientFill(rightSh);
            g.fillRect(k.withLeft(k.getRight() - 5.0f));

            // Clean understated AN1x seafoam-teal active bar near key nose
            g.setColour(juce::Colour(Palette::kBandTeal));
            g.fillRoundedRectangle(face.getCentreX() - face.getWidth() * 0.24f,
                                   face.getBottom() - 5.0f,
                                   face.getWidth() * 0.48f, 2.4f, 1.2f);
        }

        // Subtle etched octave mark on every C
        if ((n % 12) == 0) {
            const int octNum = (n / 12) - 2; // The AN1x names MIDI 60 C3.
            g.setColour(down ? juce::Colour(0xFF15453C) : juce::Colour(0xFF83868A));
            g.setFont(fontCondensed(8.8f));
            g.drawText("C" + juce::String(octNum),
                       int(face.getX()), int(face.getBottom() - 20.0f),
                       int(face.getWidth()), 11, juce::Justification::centred);
        }
    }

    // Continuous deep ambient shadow cast across top of white keys by overhanging blue brow
    {
        juce::ColourGradient topShadow(juce::Colours::black.withAlpha(0.60f), 0.0f, 0.0f,
                                       juce::Colours::transparentBlack, 0.0f, 15.0f, false);
        g.setGradientFill(topShadow);
        g.fillRect(0.0f, 0.0f, w, 15.0f);
    }

    // Pass 2: Sculpted glossy piano-black sharps
    for (int n = kLowestNote; n <= kHighestNote; ++n) {
        if (!isBlackKey(n)) continue;

        const auto r = getKeyRect(n);
        const bool down  = noteDown[size_t(n)];
        const bool hover = (hoverNote_ == n && !down);

        // Soft studio cast drop shadow onto adjacent white keys
        const float shOffX = down ? 1.4f : 3.2f;
        const float shOffY = down ? 2.0f : 4.8f;
        g.setColour(juce::Colours::black.withAlpha(down ? 0.28f : 0.36f));
        g.fillRoundedRectangle(r.translated(shOffX, shOffY), 2.8f);
        g.setColour(juce::Colours::black.withAlpha(0.20f));
        g.fillRoundedRectangle(r.translated(shOffX * 0.5f, shOffY * 0.5f), 2.2f);

        const auto bk = down ? r.translated(0.0f, 1.6f) : r;

        // Outer molded glossy ebony skirt
        juce::ColourGradient outerGrad(juce::Colour(0xFF20252E), bk.getX(), bk.getY(),
                                       juce::Colour(0xFF080A0E), bk.getX(), bk.getBottom(), false);
        g.setGradientFill(outerGrad);
        g.fillRoundedRectangle(bk, 2.4f);

        // Angled glossy front nose ramp catching overhead light
        const float rampH = down ? 8.0f : 12.0f;
        const auto ramp = bk.reduced(1.4f, 1.0f).removeFromBottom(rampH);
        juce::ColourGradient rampGrad(
            down ? juce::Colour(0xFF2B8E77) : juce::Colour(0xFF424956),
            ramp.getX(), ramp.getY(),
            down ? juce::Colour(0xFF133A32) : juce::Colour(0xFF10131A),
            ramp.getX(), ramp.getBottom(), false);
        g.setGradientFill(rampGrad);
        g.fillRoundedRectangle(ramp, 1.8f);

        // Tapered raised top playing surface
        const auto topCap = bk.reduced(2.2f, 0.0f).withTrimmedTop(1.0f).withTrimmedBottom(rampH + 0.5f);
        juce::ColourGradient topGrad(
            down  ? juce::Colour(0xFF224F46) : (hover ? juce::Colour(0xFF39404D) : juce::Colour(0xFF2E3440)),
            topCap.getX(), topCap.getY(),
            down  ? juce::Colour(0xFF122723) : juce::Colour(0xFF141820),
            topCap.getX(), topCap.getBottom(), false);
        g.setGradientFill(topGrad);
        g.fillRoundedRectangle(topCap, 1.6f);

        // Crisp left specular ridge & front bevel catch-light
        g.setColour(juce::Colours::white.withAlpha(down ? 0.22f : 0.18f));
        g.drawVerticalLine(int(topCap.getX() + 0.5f), topCap.getY() + 2.0f, topCap.getBottom() - 2.0f);
        g.setColour(down ? juce::Colour(Palette::kBandTeal).withAlpha(0.92f)
                         : juce::Colours::white.withAlpha(0.28f));
        g.drawHorizontalLine(int(topCap.getBottom()), topCap.getX() + 1.0f, topCap.getRight() - 1.0f);

        if (down) {
            g.setColour(juce::Colour(Palette::kBandTeal));
            g.fillRoundedRectangle(topCap.getCentreX() - topCap.getWidth() * 0.28f,
                                   topCap.getBottom() - 5.2f,
                                   topCap.getWidth() * 0.56f, 2.2f, 1.0f);
        }

        g.setColour(juce::Colours::black.withAlpha(0.78f));
        g.drawRoundedRectangle(bk, 2.4f, 0.85f);
    }

    // Subtle dark recess shadow along bottom lip of keybed
    g.setColour(juce::Colours::black.withAlpha(0.62f));
    g.drawHorizontalLine(int(h - 1.0f), 0.0f, w);
}

void An1xKeyboard::mouseDown(const juce::MouseEvent& e) {
    if (e.mods.isPopupMenu() || e.mods.isAltDown() || e.mods.isMiddleButtonDown())
        return;
    const int n = hitTestNote(e.position);
    if (n < 0) return;
    mouseDownNote_ = n;
    state_.noteOn(1, n, velocityFromY(e.position.y, isBlackKey(n)));
    repaint();
}

void An1xKeyboard::mouseDrag(const juce::MouseEvent& e) {
    if (e.mods.isPopupMenu() || e.mods.isAltDown() || e.mods.isMiddleButtonDown())
        return;
    const int n = hitTestNote(e.position);
    if (n == mouseDownNote_) return;
    if (mouseDownNote_ >= 0) state_.noteOff(1, mouseDownNote_, 0.0f);
    mouseDownNote_ = n;
    if (mouseDownNote_ >= 0) {
        state_.noteOn(1, mouseDownNote_, velocityFromY(e.position.y, isBlackKey(mouseDownNote_)));
    }
    repaint();
}

void An1xKeyboard::mouseUp(const juce::MouseEvent& e) {
    if (e.mods.isRightButtonDown() && !e.mods.isLeftButtonDown())
        return;
    releaseMouseNote();
}

void An1xKeyboard::releaseMouseNote() {
    if (mouseDownNote_ < 0) return;
    state_.noteOff(1, mouseDownNote_, 0.0f);
    mouseDownNote_ = -1;
    repaint();
}

void An1xKeyboard::mouseMove(const juce::MouseEvent& e) {
    const int n = hitTestNote(e.position);
    if (n == hoverNote_) return;
    hoverNote_ = n;
    repaint();
}

void An1xKeyboard::mouseExit(const juce::MouseEvent&) {
    if (hoverNote_ == -1) return;
    hoverNote_ = -1;
    repaint();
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
