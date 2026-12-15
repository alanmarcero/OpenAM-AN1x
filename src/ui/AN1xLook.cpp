/* SPDX-License-Identifier: MPL-2.0 */
#include "AN1xLook.h"
#include <algorithm>
#include <cmath>

namespace an1xui {

void drawChassisScrew(juce::Graphics& g, float cx, float cy, float r) {
    // Countersunk shadow well
    g.setColour(juce::Colours::black.withAlpha(0.65f));
    g.fillEllipse(cx - r - 0.8f, cy - r - 0.8f, (r + 0.8f) * 2.0f, (r + 0.8f) * 2.0f);

    // Metallic domed screw head
    juce::ColourGradient head(juce::Colour(0xFF4A5362), cx - r * 0.45f, cy - r * 0.55f,
                              juce::Colour(0xFF151920), cx + r * 0.45f, cy + r * 0.65f, false);
    g.setGradientFill(head);
    g.fillEllipse(cx - r, cy - r, r * 2.0f, r * 2.0f);

    g.setColour(juce::Colours::white.withAlpha(0.16f));
    g.drawEllipse(cx - r + 0.4f, cy - r + 0.4f, (r - 0.4f) * 2.0f, (r - 0.4f) * 2.0f, 0.7f);

    // Cross / Phillips slot
    const float s = r * 0.52f;
    g.setColour(juce::Colour(0xFF0A0C10));
    g.drawLine(cx - s, cy - s * 0.15f, cx + s, cy + s * 0.15f, 1.35f);
    g.drawLine(cx + s * 0.15f, cy - s, cx - s * 0.15f, cy + s, 1.35f);
}

void drawLedJewel(juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col, bool lit, float intensity) {
    const float cr = std::min(r.getWidth(), r.getHeight()) * 0.45f;
    if (lit) {
        const float a = std::clamp(intensity, 0.35f, 1.0f);
        // Soft wide outer bloom
        g.setColour(col.withAlpha(0.16f * a));
        g.fillRoundedRectangle(r.expanded(4.2f, 3.2f), cr + 3.0f);
        // Inner warm halo
        g.setColour(col.withAlpha(0.36f * a));
        g.fillRoundedRectangle(r.expanded(2.0f, 1.5f), cr + 1.5f);
        // Core lens
        g.setColour(col.withAlpha(0.95f * a));
        g.fillRoundedRectangle(r, cr);
        // Hot specular core center
        g.setColour(juce::Colours::white.withAlpha(0.75f * a));
        g.fillRoundedRectangle(r.reduced(r.getWidth() * 0.22f, r.getHeight() * 0.26f), cr * 0.6f);
    } else {
        // Dark unlit jewel lens inside bezel
        g.setColour(col.darker(0.84f).withSaturation(0.35f));
        g.fillRoundedRectangle(r, cr);
        g.setColour(juce::Colours::black.withAlpha(0.65f));
        g.drawRoundedRectangle(r, cr, 0.75f);
        g.setColour(juce::Colours::white.withAlpha(0.08f));
        g.fillRoundedRectangle(r.reduced(r.getWidth() * 0.25f, r.getHeight() * 0.30f).translated(0.0f, -0.5f), cr * 0.5f);
    }
}

// -----------------------------------------------------------------------------
// AN1xLookAndFeel (Photorealistic 3D Knurled Yamaha AN1x Knobs)
// -----------------------------------------------------------------------------

AN1xLookAndFeel::AN1xLookAndFeel() {
    setColour(juce::PopupMenu::backgroundColourId, juce::Colour(0xFF0E1726));
    setColour(juce::PopupMenu::textColourId, juce::Colour(Palette::kSilkBright));
    setColour(juce::PopupMenu::highlightedBackgroundColourId, juce::Colour(0xFF2158AD));
    setColour(juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
}

void AN1xLookAndFeel::drawRotarySlider(juce::Graphics& g, int x, int y, int width, int height,
                                       float sliderPos, float startAngle, float endAngle,
                                       juce::Slider& slider) {
    auto bounds = juce::Rectangle<float>(float(x), float(y), float(width), float(height)).reduced(1.5f);
    const float radius = std::min(bounds.getWidth(), bounds.getHeight()) * 0.5f;
    const float cx = bounds.getCentreX();
    const float cy = bounds.getCentreY();
    const float angle = startAngle + sliderPos * (endAngle - startAngle);
    const bool large = (radius >= 24.0f);

    // 1. Precision silkscreen scale ticks around outer perimeter
    const int numTicks = large ? 15 : 11;
    for (int i = 0; i < numTicks; ++i) {
        float frac = float(i) / float(numTicks - 1);
        float a = startAngle + frac * (endAngle - startAngle);
        bool major = (i == 0 || i == numTicks / 2 || i == numTicks - 1);
        bool litTick = (frac <= sliderPos + 0.001f);
        float r0 = radius * (major ? 0.85f : 0.89f);
        float r1 = radius * 0.99f;
        float x0 = cx + std::sin(a) * r0;
        float y0 = cy - std::cos(a) * r0;
        float x1 = cx + std::sin(a) * r1;
        float y1 = cy - std::cos(a) * r1;
        g.setColour(litTick
            ? juce::Colour(Palette::kAccentCyan).withAlpha(major ? 0.95f : 0.72f)
            : juce::Colour(Palette::kSilkBright).withAlpha(major ? 0.55f : 0.24f));
        g.drawLine(x0, y0, x1, y1, major ? 1.45f : 0.95f);
    }

    // 2. Subtle dark value track + glowing cyan value arc
    const float arcR = radius * 0.79f;
    {
        juce::Path track;
        track.addCentredArc(cx, cy, arcR, arcR, 0.0f, startAngle, endAngle, true);
        g.setColour(juce::Colours::black.withAlpha(0.38f));
        g.strokePath(track, juce::PathStrokeType(large ? 2.4f : 1.9f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        juce::Path active;
        active.addCentredArc(cx, cy, arcR, arcR, 0.0f, startAngle, angle, true);
        g.setColour(juce::Colour(Palette::kAccentCyan).withAlpha(0.28f));
        g.strokePath(active, juce::PathStrokeType(large ? 4.4f : 3.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour(juce::Colour(Palette::kAccentCyan).withAlpha(0.92f));
        g.strokePath(active, juce::PathStrokeType(large ? 2.0f : 1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    // 3. Multi-layer studio cast shadow beneath 3D knob body
    const float baseR = radius * 0.70f;
    g.setColour(juce::Colours::black.withAlpha(0.42f));
    g.fillEllipse(cx - baseR + 1.5f, cy - baseR + 4.0f, baseR * 2.0f, baseR * 2.0f);
    g.setColour(juce::Colours::black.withAlpha(0.55f));
    g.fillEllipse(cx - baseR + 0.6f, cy - baseR + 2.0f, baseR * 2.0f, baseR * 2.0f);

    // 4. Machined aluminum/graphite flared base skirt
    juce::ColourGradient skirtGrad(juce::Colour(0xFF475163), cx - baseR * 0.45f, cy - baseR * 0.85f,
                                   juce::Colour(0xFF0C0F16), cx + baseR * 0.45f, cy + baseR * 0.90f, false);
    g.setGradientFill(skirtGrad);
    g.fillEllipse(cx - baseR, cy - baseR, baseR * 2.0f, baseR * 2.0f);

    // Subtle fluted rubber knurling ridges around skirt edge (24 grooves rotating with knob!)
    if (large) {
        constexpr int kFlutes = 24;
        for (int i = 0; i < kFlutes; ++i) {
            float fa = angle + (float(i) / float(kFlutes)) * juce::MathConstants<float>::twoPi;
            float rIn  = baseR * 0.78f;
            float rOut = baseR * 0.96f;
            g.setColour(juce::Colours::black.withAlpha(0.32f));
            g.drawLine(cx + std::sin(fa) * rIn, cy - std::cos(fa) * rIn,
                       cx + std::sin(fa) * rOut, cy - std::cos(fa) * rOut, 1.0f);
        }
    }

    // Outer chamfer highlight rim
    g.setColour(slider.isMouseOverOrDragging()
                    ? juce::Colour(Palette::kAccentCyan).withAlpha(0.85f)
                    : juce::Colours::white.withAlpha(0.22f));
    g.drawEllipse(cx - baseR + 0.4f, cy - baseR + 0.4f, (baseR - 0.4f) * 2.0f, (baseR - 0.4f) * 2.0f, 0.9f);

    // 5. Elevated matte-charcoal machined top cap with radial sheen
    const float capR = baseR * 0.76f;
    juce::ColourGradient capGrad(juce::Colour(0xFF333B49), cx - capR * 0.35f, cy - capR * 0.70f,
                                 juce::Colour(0xFF12161E), cx + capR * 0.35f, cy + capR * 0.80f, false);
    g.setGradientFill(capGrad);
    g.fillEllipse(cx - capR, cy - capR, capR * 2.0f, capR * 2.0f);

    // Fine machined silver-gray inner ring bevel
    g.setColour(juce::Colours::white.withAlpha(0.14f));
    g.drawEllipse(cx - capR, cy - capR, capR * 2.0f, capR * 2.0f, 0.85f);

    // Subtle inner concave dish
    const float dishR = capR * 0.62f;
    juce::ColourGradient dishGrad(juce::Colour(0xFF141820), cx, cy - dishR,
                                  juce::Colour(0xFF242A35), cx, cy + dishR, false);
    g.setGradientFill(dishGrad);
    g.fillEllipse(cx - dishR, cy - dishR, dishR * 2.0f, dishR * 2.0f);

    // 6. Crisp bright white Yamaha machined indicator bar
    const float p0 = capR * 0.15f;
    const float p1 = baseR * 0.84f;
    const float sx0 = cx + std::sin(angle) * p0, sy0 = cy - std::cos(angle) * p0;
    const float sx1 = cx + std::sin(angle) * p1, sy1 = cy - std::cos(angle) * p1;
    g.setColour(juce::Colours::black.withAlpha(0.55f));
    g.drawLine(sx0 + 0.6f, sy0 + 0.9f, sx1 + 0.6f, sy1 + 0.9f, large ? 2.6f : 2.0f);
    g.setColour(juce::Colours::white);
    g.drawLine(sx0, sy0, sx1, sy1, large ? 2.3f : 1.8f);
}

void AN1xLookAndFeel::drawPopupMenuBackground(juce::Graphics& g, int width, int height) {
    g.fillAll(juce::Colour(0xFF0C1524));
    g.setColour(juce::Colour(Palette::kAccentCyan).withAlpha(0.5f));
    g.drawRect(0, 0, width, height, 1);
}

void AN1xLookAndFeel::drawPopupMenuItem(juce::Graphics& g, const juce::Rectangle<int>& area,
                                        bool isSeparator, bool isActive, bool isHighlighted,
                                        bool isTicked, bool hasSubMenu, const juce::String& text,
                                        const juce::String& shortcutKeyText, const juce::Drawable* icon,
                                        const juce::Colour* textColourToUse) {
    if (isSeparator) {
        g.setColour(juce::Colour(0x35A7C2EB));
        g.fillRect(area.reduced(8, 0).withHeight(1).withY(area.getCentreY()));
        return;
    }
    if (isHighlighted && isActive) {
        g.setColour(juce::Colour(0xFF2158AD));
        g.fillRoundedRectangle(area.reduced(3, 1).toFloat(), 3.0f);
    }
    auto r = area.reduced(10, 0);
    if (isTicked) {
        g.setColour(juce::Colour(Palette::kLcdGlowCtr));
        g.fillEllipse(float(r.getX()), float(r.getCentreY() - 3), 6.0f, 6.0f);
        r.removeFromLeft(12);
    }
    g.setColour(textColourToUse ? *textColourToUse
                                : (isHighlighted ? juce::Colours::white : juce::Colour(Palette::kSilkBright)));
    g.setFont(juce::FontOptions(12.5f));
    g.drawFittedText(text, r, juce::Justification::centredLeft, 1);
    if (hasSubMenu) {
        g.setColour(juce::Colour(Palette::kSilkMuted));
        g.drawFittedText(">", area.reduced(8, 0), juce::Justification::centredRight, 1);
    }
    (void)shortcutKeyText;
    (void)icon;
}

// -----------------------------------------------------------------------------
// An1xButton (Sculpted Hardware Key with Recessed Well & Physical LED Jewel)
// -----------------------------------------------------------------------------

An1xButton::An1xButton(const juce::String& label, Style style, bool hasLed)
    : label_(label), style_(style), hasLed_(hasLed) {
    setMouseCursor(juce::MouseCursor::PointingHandCursor);
}

void An1xButton::setLedLit(bool lit) {
    if (ledLit_ != lit) {
        ledLit_ = lit;
        repaint();
    }
}

void An1xButton::setActive(bool active) {
    if (active_ != active) {
        active_ = active;
        repaint();
    }
}

void An1xButton::paint(juce::Graphics& g) {
    auto outer = getLocalBounds().toFloat();
    const float cr = (style_ == Style::UtilitySwitch) ? 3.5f : 4.2f;

    // 1. Recessed dark bezel cutout well in the cobalt aluminum chassis
    g.setColour(juce::Colour(0xFF060A11));
    g.fillRoundedRectangle(outer, cr + 1.0f);
    g.setColour(juce::Colours::white.withAlpha(0.10f));
    g.drawHorizontalLine(int(outer.getBottom() - 0.5f), outer.getX() + 3.0f, outer.getRight() - 3.0f);

    // 2. Physical keycap inset inside well
    auto b = outer.reduced(1.4f, 1.4f);
    if (pressed_) b.translate(0.0f, 0.8f);

    juce::Colour topCol, midCol, botCol, borderCol, textCol;
    switch (style_) {
        case Style::UtilitySwitch:
            topCol    = active_ ? juce::Colour(0xFF2869C7) : juce::Colour(0xFF263042);
            midCol    = active_ ? juce::Colour(0xFF1A4E9B) : juce::Colour(0xFF1A2230);
            botCol    = active_ ? juce::Colour(0xFF12366E) : juce::Colour(0xFF10151F);
            borderCol = active_ ? juce::Colour(Palette::kAccentCyan).withAlpha(0.75f)
                                : juce::Colour(0xFF475874);
            textCol   = active_ ? juce::Colours::white : juce::Colour(Palette::kSilkBright);
            break;
        case Style::AccentKey:
            topCol    = juce::Colour(0xFF336CC2);
            midCol    = juce::Colour(0xFF225099);
            botCol    = juce::Colour(0xFF16366B);
            borderCol = juce::Colour(0xFF72A7F5).withAlpha(0.75f);
            textCol   = juce::Colours::white;
            break;
        case Style::SceneKey:
            topCol    = juce::Colour(0xFF313B4C);
            midCol    = juce::Colour(0xFF202733);
            botCol    = juce::Colour(0xFF141922);
            borderCol = ledLit_ ? ledColour_.withAlpha(0.82f) : juce::Colour(0xFF556682);
            textCol   = juce::Colours::white;
            break;
        case Style::KeypadKey:
            topCol    = juce::Colour(0xFF2F3746);
            midCol    = juce::Colour(0xFF202631);
            botCol    = juce::Colour(0xFF13171F);
            borderCol = juce::Colour(0xFF52617A);
            textCol   = juce::Colours::white;
            break;
        case Style::GroupKey:
        case Style::DarkKey:
        default:
            topCol    = juce::Colour(0xFF2B3444);
            midCol    = juce::Colour(0xFF1D2430);
            botCol    = juce::Colour(0xFF121720);
            borderCol = ledLit_ ? ledColour_.withAlpha(0.78f) : juce::Colour(0xFF4B5B75);
            textCol   = juce::Colour(Palette::kSilkBright);
            break;
    }

    if (pressed_) {
        topCol = midCol.darker(0.22f);
        midCol = botCol.darker(0.18f);
        botCol = botCol.darker(0.32f);
    } else if (hovered_) {
        topCol = topCol.brighter(0.14f);
        midCol = midCol.brighter(0.10f);
    }

    // 3-stop sculpted polymer cap gradient
    juce::ColourGradient cap(topCol, b.getX(), b.getY(), botCol, b.getX(), b.getBottom(), false);
    cap.addColour(0.45, midCol);
    g.setGradientFill(cap);
    g.fillRoundedRectangle(b, cr);

    // Subtle recessed top highlight bevel & bottom skirt shadow
    if (!pressed_) {
        g.setColour(juce::Colours::white.withAlpha(0.18f));
        g.drawHorizontalLine(int(b.getY() + 1.0f), b.getX() + 3.0f, b.getRight() - 3.0f);
        g.setColour(juce::Colours::black.withAlpha(0.45f));
        g.drawHorizontalLine(int(b.getBottom() - 1.0f), b.getX() + 3.0f, b.getRight() - 3.0f);
    }

    g.setColour(borderCol.withAlpha(0.78f));
    g.drawRoundedRectangle(b, cr, 0.9f);

    // Optional physical LED jewel embedded at top center
    auto textArea = b.reduced(3.0f, 1.5f);
    if (hasLed_) {
        auto ledRect = juce::Rectangle<float>(b.getCentreX() - 9.0f, b.getY() + 4.0f, 18.0f, 3.8f);
        drawLedJewel(g, ledRect, ledColour_, ledLit_, 1.0f);
        textArea.removeFromTop(9.0f);
    }

    g.setColour(textCol);
    if (subLabel_.isNotEmpty()) {
        float h = textArea.getHeight();
        float bigFont = (style_ == Style::KeypadKey || label_.length() <= 2) ? 15.5f : 10.5f;
        g.setFont(juce::FontOptions(bigFont, juce::Font::bold));
        g.drawFittedText(label_, textArea.withHeight(h * 0.58f).toNearestInt(), juce::Justification::centred, 1);
        g.setColour(style_ == Style::AccentKey ? juce::Colour(Palette::kChromeLight).withAlpha(0.88f)
                                               : juce::Colour(Palette::kSilkMuted));
        g.setFont(juce::FontOptions(8.2f, juce::Font::bold));
        g.drawFittedText(subLabel_, textArea.withTrimmedTop(h * 0.54f).toNearestInt(), juce::Justification::centred, 1);
    } else {
        float fontSz = (style_ == Style::KeypadKey) ? 14.0f
                     : (style_ == Style::UtilitySwitch) ? 9.8f
                     : (style_ == Style::SceneKey) ? 11.2f : 9.8f;
        g.setFont(juce::FontOptions(fontSz, juce::Font::bold));
        g.drawFittedText(label_, textArea.toNearestInt(), juce::Justification::centred, 1);
    }
}

void An1xButton::mouseDown(const juce::MouseEvent&) {
    pressed_ = true;
    repaint();
    if (onStateChange) onStateChange(true);
}

void An1xButton::mouseUp(const juce::MouseEvent& e) {
    bool wasPressed = pressed_;
    pressed_ = false;
    repaint();
    if (wasPressed) {
        if (onStateChange) onStateChange(false);
        if (onClick && getLocalBounds().contains(e.getPosition())) onClick();
    }
}

// -----------------------------------------------------------------------------
// WheelControl (Sculpted 3D Pitch / Mod Wheel)
// -----------------------------------------------------------------------------

WheelControl::WheelControl(const juce::String& name, bool springReturn)
    : name_(name), springReturn_(springReturn), value_(0.0f) {
    setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
}

void WheelControl::setValue(float v, bool notify) {
    float clamped = springReturn_ ? std::clamp(v, -1.0f, 1.0f) : std::clamp(v, 0.0f, 1.0f);
    if (std::fabs(clamped - value_) > 1e-4f) {
        value_ = clamped;
        repaint();
        if (notify && onChange) onChange(value_);
    }
}

void WheelControl::paint(juce::Graphics& g) {
    auto b = getLocalBounds().toFloat();
    auto labelArea = b.removeFromBottom(16.0f);
    auto well = b.reduced(4.0f, 3.0f);

    // Sculpted chamfered bezel surround
    g.setColour(juce::Colour(0xFF060910));
    g.fillRoundedRectangle(well, 7.0f);
    g.setColour(juce::Colours::white.withAlpha(0.14f));
    g.drawRoundedRectangle(well.expanded(0.6f), 7.5f, 0.9f);
    g.setColour(juce::Colour(0xFF2A3E60));
    g.drawRoundedRectangle(well, 7.0f, 1.0f);

    // Deep recessed slot interior
    auto slot = well.reduced(5.0f, 5.0f);
    g.setColour(juce::Colours::black);
    g.fillRoundedRectangle(slot, 4.0f);

    // Cylindrical 3D rubber wheel with authentic overhead studio lighting
    auto wheel = slot.reduced(3.5f, 2.0f);
    juce::ColourGradient cyl(juce::Colour(0xFF0A0D13), wheel.getX(), wheel.getY(),
                             juce::Colour(0xFF080B10), wheel.getX(), wheel.getBottom(), false);
    cyl.addColour(0.22, juce::Colour(0xFF28303E));
    cyl.addColour(0.42, juce::Colour(0xFF434E61));
    cyl.addColour(0.58, juce::Colour(0xFF2C3442));
    cyl.addColour(0.82, juce::Colour(0xFF141820));
    g.setGradientFill(cyl);
    g.fillRoundedRectangle(wheel, 3.5f);

    // Horizontal side-curvature specular gradient across wheel edges
    juce::ColourGradient edgeShade(juce::Colours::black.withAlpha(0.42f), wheel.getX(), wheel.getCentreY(),
                                   juce::Colours::black.withAlpha(0.42f), wheel.getRight(), wheel.getCentreY(), false);
    edgeShade.addColour(0.20, juce::Colours::white.withAlpha(0.06f));
    edgeShade.addColour(0.50, juce::Colours::transparentBlack);
    edgeShade.addColour(0.80, juce::Colours::white.withAlpha(0.04f));
    g.setGradientFill(edgeShade);
    g.fillRoundedRectangle(wheel, 3.5f);

    // Molded rubber grip ribs
    for (float ry = wheel.getY() + 6.0f; ry < wheel.getBottom() - 5.0f; ry += 4.5f) {
        g.setColour(juce::Colours::black.withAlpha(0.36f));
        g.drawHorizontalLine(int(ry), wheel.getX() + 1.5f, wheel.getRight() - 1.5f);
        g.setColour(juce::Colours::white.withAlpha(0.05f));
        g.drawHorizontalLine(int(ry + 1.0f), wheel.getX() + 2.0f, wheel.getRight() - 2.0f);
    }

    // Deep recessed top & bottom shadow vignettes where wheel curves into chassis
    {
        juce::ColourGradient topV(juce::Colours::black.withAlpha(0.75f), 0.0f, wheel.getY(),
                                  juce::Colours::transparentBlack, 0.0f, wheel.getY() + 22.0f, false);
        g.setGradientFill(topV);
        g.fillRoundedRectangle(wheel.withHeight(22.0f), 3.0f);

        juce::ColourGradient botV(juce::Colours::transparentBlack, 0.0f, wheel.getBottom() - 22.0f,
                                  juce::Colours::black.withAlpha(0.75f), 0.0f, wheel.getBottom(), false);
        g.setGradientFill(botV);
        g.fillRoundedRectangle(wheel.withTop(wheel.getBottom() - 22.0f), 3.0f);
    }

    // Center detent tick outside well for Pitch wheel
    if (springReturn_) {
        float cy = well.getCentreY();
        g.setColour(juce::Colour(Palette::kSilkBright).withAlpha(0.55f));
        g.drawLine(well.getX() - 3.5f, cy, well.getX() - 0.5f, cy, 1.3f);
        g.drawLine(well.getRight() + 0.5f, cy, well.getRight() + 3.5f, cy, 1.3f);
    }

    // Recessed tactile thumb notch with glowing LED bar
    float normY = springReturn_ ? (0.5f - value_ * 0.40f) : (0.88f - value_ * 0.76f);
    float ny = wheel.getY() + normY * wheel.getHeight();
    auto notch = juce::Rectangle<float>(wheel.getX() + 2.0f, ny - 4.2f, wheel.getWidth() - 4.0f, 8.4f);
    g.setColour(juce::Colour(0xFF07090D));
    g.fillRoundedRectangle(notch, 2.2f);
    drawLedJewel(g, notch.reduced(2.5f, 2.2f),
                 springReturn_ ? juce::Colour(Palette::kAccentAmber) : juce::Colour(Palette::kAccentCyan),
                 true, 0.92f);

    // Crisp silkscreen label
    g.setColour(juce::Colour(Palette::kSilkBright).withAlpha(0.88f));
    g.setFont(juce::FontOptions(9.5f, juce::Font::bold));
    g.drawFittedText(name_, labelArea.toNearestInt(), juce::Justification::centred, 1);
}

void WheelControl::mouseDown(const juce::MouseEvent& e) {
    dragStartVal_ = value_;
    dragStartY_   = float(e.y);
}

void WheelControl::mouseDrag(const juce::MouseEvent& e) {
    float dy = dragStartY_ - float(e.y);
    float rangePx = std::max(44.0f, float(getHeight()) * 0.65f);
    float delta = dy / rangePx;
    if (springReturn_) setValue(dragStartVal_ + delta * 2.0f, true);
    else               setValue(dragStartVal_ + delta, true);
}

void WheelControl::mouseUp(const juce::MouseEvent&) {
    if (springReturn_) setValue(0.0f, true);
}

void WheelControl::mouseDoubleClick(const juce::MouseEvent&) {
    setValue(0.0f, true);
}

// -----------------------------------------------------------------------------
// RibbonControl (Yamaha AN1x Capacitive X / Z Ribbon Strip)
// -----------------------------------------------------------------------------

RibbonControl::RibbonControl() {
    setMouseCursor(juce::MouseCursor::CrosshairCursor);
}

void RibbonControl::paint(juce::Graphics& g) {
    auto b = getLocalBounds().toFloat();
    auto hdr = b.removeFromTop(15.0f);
    g.setColour(juce::Colour(Palette::kSilkBright).withAlpha(0.88f));
    g.setFont(juce::FontOptions(9.2f, juce::Font::bold));
    g.drawText("RIBBON CONTROLLER", hdr.toNearestInt(), juce::Justification::centredLeft);
    g.setColour(juce::Colour(Palette::kAccentCyan).withAlpha(0.85f));
    g.setFont(juce::FontOptions(8.5f, juce::Font::bold));
    g.drawText("X / Z", hdr.toNearestInt(), juce::Justification::centredRight);

    auto scaleRow = b.removeFromBottom(12.0f);
    auto pad = b.reduced(0.5f, 2.0f);

    // Recessed smoked-glass groove
    g.setColour(juce::Colour(0xFF05080F));
    g.fillRoundedRectangle(pad, 6.0f);
    juce::ColourGradient groove(juce::Colour(0xFF0A101B), pad.getX(), pad.getY(),
                                juce::Colour(0xFF141D2E), pad.getX(), pad.getBottom(), false);
    g.setGradientFill(groove);
    g.fillRoundedRectangle(pad.reduced(1.5f), 5.0f);

    g.setColour(touched_ ? juce::Colour(Palette::kAccentCyan) : juce::Colour(0xFF3A5784));
    g.drawRoundedRectangle(pad, 6.0f, 1.1f);

    auto inner = pad.reduced(7.0f, 6.0f);

    // Subtle capacitive guide ticks along top & bottom edges
    for (int i = 0; i <= 8; ++i) {
        float tx = inner.getX() + (float(i) / 8.0f) * inner.getWidth();
        bool ctr = (i == 4);
        float th = ctr ? 9.0f : 5.5f;
        g.setColour(juce::Colour(ctr ? Palette::kAccentCyan : Palette::kSilkBright).withAlpha(ctr ? 0.55f : 0.22f));
        g.drawLine(tx, inner.getY(), tx, inner.getY() + th, ctr ? 1.3f : 0.85f);
        g.drawLine(tx, inner.getBottom() - th, tx, inner.getBottom(), ctr ? 1.3f : 0.85f);
    }

    if (touched_) {
        // Full horizontal sensor track line
        g.setColour(juce::Colour(Palette::kAccentCyan).withAlpha(0.22f));
        g.drawHorizontalLine(int(inner.getCentreY()), inner.getX(), inner.getRight());

        float px = inner.getX() + xPos_ * inner.getWidth();
        float glowW = 10.0f + zPos_ * 18.0f;
        g.setColour(juce::Colour(Palette::kAccentCyan).withAlpha(0.24f + zPos_ * 0.34f));
        g.fillRoundedRectangle(px - glowW * 0.5f, inner.getY(), glowW, inner.getHeight(), 3.0f);
        g.setColour(juce::Colours::white);
        g.fillRoundedRectangle(px - 1.5f, inner.getY(), 3.0f, inner.getHeight(), 1.5f);
    } else {
        // Broken sensor track line flanking the resting label + subtle center sensor jewel
        const float midY = inner.getCentreY();
        g.setColour(juce::Colour(Palette::kAccentCyan).withAlpha(0.18f));
        g.drawHorizontalLine(int(midY), inner.getX(), inner.getCentreX() - 42.0f);
        g.drawHorizontalLine(int(midY), inner.getCentreX() + 42.0f, inner.getRight());

        g.setColour(juce::Colour(Palette::kSilkMuted).withAlpha(0.62f));
        g.setFont(juce::FontOptions(8.4f, juce::Font::bold));
        g.drawFittedText("TOUCH & SLIDE", inner.toNearestInt(), juce::Justification::centred, 1);

        // Subtle glowing resting sensor pip at center zero detent
        drawLedJewel(g, { inner.getCentreX() - 2.5f, inner.getY() + 13.0f, 5.0f, 2.2f },
                     juce::Colour(Palette::kAccentCyan), true, 0.55f);
    }

    // Precision scale labels underneath
    g.setColour(juce::Colour(Palette::kSilkMuted).withAlpha(0.70f));
    g.setFont(juce::FontOptions(8.0f, juce::Font::bold));
    g.drawText("-64", scaleRow.toNearestInt(), juce::Justification::centredLeft);
    g.drawText("0",   scaleRow.toNearestInt(), juce::Justification::centred);
    g.drawText("+64", scaleRow.toNearestInt(), juce::Justification::centredRight);
}

void RibbonControl::updateFromMouse(const juce::MouseEvent& e) {
    auto inner = getLocalBounds().toFloat().withTrimmedTop(17.0f).withTrimmedBottom(14.0f).reduced(7.0f, 6.0f);
    xPos_ = std::clamp((float(e.x) - inner.getX()) / std::max(1.0f, inner.getWidth()), 0.0f, 1.0f);
    zPos_ = std::clamp(1.0f - (float(e.y) - inner.getY()) / std::max(1.0f, inner.getHeight()), 0.15f, 1.0f);
    repaint();
    if (onTouch) onTouch(xPos_, zPos_, true);
}

void RibbonControl::mouseDown(const juce::MouseEvent& e) {
    touched_ = true;
    updateFromMouse(e);
}

void RibbonControl::mouseDrag(const juce::MouseEvent& e) {
    if (touched_) updateFromMouse(e);
}

void RibbonControl::mouseUp(const juce::MouseEvent&) {
    touched_ = false;
    zPos_ = 0.0f;
    repaint();
    if (onTouch) onTouch(xPos_, 0.0f, false);
}

} // namespace an1xui
