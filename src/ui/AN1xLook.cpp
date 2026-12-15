/* SPDX-License-Identifier: MPL-2.0 */
#include "AN1xLook.h"
#include <algorithm>
#include <cmath>

namespace an1xui {

AN1xLookAndFeel::AN1xLookAndFeel() {
    setColour(juce::PopupMenu::backgroundColourId, juce::Colour(0xFF101929));
    setColour(juce::PopupMenu::textColourId, juce::Colour(Palette::kSilkWhite));
    setColour(juce::PopupMenu::highlightedBackgroundColourId, juce::Colour(0xFF2357A6));
    setColour(juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
}

void AN1xLookAndFeel::drawRotarySlider(juce::Graphics& g, int x, int y, int width, int height,
                                       float sliderPos, float startAngle, float endAngle,
                                       juce::Slider& slider) {
    auto bounds = juce::Rectangle<float>(float(x), float(y), float(width), float(height)).reduced(2.0f);
    const float radius = std::min(bounds.getWidth(), bounds.getHeight()) * 0.5f;
    const float cx = bounds.getCentreX();
    const float cy = bounds.getCentreY();
    const float angle = startAngle + sliderPos * (endAngle - startAngle);

    // Subtle Yamaha radial tick marks around the skirt
    const int numTicks = 11;
    for (int i = 0; i < numTicks; ++i) {
        float frac = float(i) / float(numTicks - 1);
        float a = startAngle + frac * (endAngle - startAngle);
        bool major = (i == 0 || i == 5 || i == 10);
        float r0 = radius * (major ? 0.86f : 0.89f);
        float r1 = radius * 0.99f;
        float x0 = cx + std::sin(a) * r0;
        float y0 = cy - std::cos(a) * r0;
        float x1 = cx + std::sin(a) * r1;
        float y1 = cy - std::cos(a) * r1;
        g.setColour(juce::Colour(Palette::kSilkWhite).withAlpha(major ? 0.72f : 0.35f));
        g.drawLine(x0, y0, x1, y1, major ? 1.35f : 0.9f);
    }

    // Active arc halo (subtle cobalt-cyan indicator)
    {
        juce::Path arc;
        arc.addCentredArc(cx, cy, radius * 0.80f, radius * 0.80f, 0.0f, startAngle, angle, true);
        g.setColour(juce::Colour(Palette::kAccentCyan).withAlpha(0.55f));
        g.strokePath(arc, juce::PathStrokeType(1.7f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    // Drop shadow beneath knob cap
    const float knobR = radius * 0.72f;
    g.setColour(juce::Colours::black.withAlpha(0.55f));
    g.fillEllipse(cx - knobR + 1.2f, cy - knobR + 2.4f, knobR * 2.0f, knobR * 2.0f);

    // Outer knurled matte-black Yamaha skirt
    juce::ColourGradient skirtGrad(juce::Colour(0xFF3A414D), cx - knobR * 0.5f, cy - knobR,
                                   juce::Colour(0xFF101319), cx + knobR * 0.5f, cy + knobR, false);
    g.setGradientFill(skirtGrad);
    g.fillEllipse(cx - knobR, cy - knobR, knobR * 2.0f, knobR * 2.0f);

    // Subtle rim bevel
    g.setColour(slider.isMouseOverOrDragging() ? juce::Colour(Palette::kAccentCyan).withAlpha(0.75f)
                                               : juce::Colour(0xFF535D6F).withAlpha(0.55f));
    g.drawEllipse(cx - knobR, cy - knobR, knobR * 2.0f, knobR * 2.0f, 1.0f);

    // Inner recessed anodized cap
    const float capR = knobR * 0.76f;
    juce::ColourGradient capGrad(juce::Colour(0xFF282D36), cx, cy - capR,
                                 juce::Colour(0xFF161A21), cx, cy + capR, false);
    g.setGradientFill(capGrad);
    g.fillEllipse(cx - capR, cy - capR, capR * 2.0f, capR * 2.0f);
    g.setColour(juce::Colours::white.withAlpha(0.08f));
    g.drawEllipse(cx - capR, cy - capR, capR * 2.0f, capR * 2.0f, 0.8f);

    // Crisp white Yamaha pointer line
    const float p0 = capR * 0.18f;
    const float p1 = knobR * 0.86f;
    g.setColour(juce::Colours::white);
    g.drawLine(cx + std::sin(angle) * p0, cy - std::cos(angle) * p0,
               cx + std::sin(angle) * p1, cy - std::cos(angle) * p1, 2.2f);
}

void AN1xLookAndFeel::drawPopupMenuBackground(juce::Graphics& g, int width, int height) {
    g.fillAll(juce::Colour(0xFF0E1828));
    g.setColour(juce::Colour(Palette::kAccentCyan).withAlpha(0.45f));
    g.drawRect(0, 0, width, height, 1);
}

void AN1xLookAndFeel::drawPopupMenuItem(juce::Graphics& g, const juce::Rectangle<int>& area,
                                        bool isSeparator, bool isActive, bool isHighlighted,
                                        bool isTicked, bool hasSubMenu, const juce::String& text,
                                        const juce::String& shortcutKeyText, const juce::Drawable* icon,
                                        const juce::Colour* textColourToUse) {
    if (isSeparator) {
        g.setColour(juce::Colour(0x33A7C2EB));
        g.fillRect(area.reduced(6, 0).withHeight(1).withY(area.getCentreY()));
        return;
    }
    if (isHighlighted && isActive) {
        g.setColour(juce::Colour(0xFF2356A4));
        g.fillRoundedRectangle(area.reduced(2, 1).toFloat(), 3.0f);
    }
    auto r = area.reduced(10, 0);
    if (isTicked) {
        g.setColour(juce::Colour(Palette::kLcdBackLight));
        g.fillEllipse(float(r.getX()), float(r.getCentreY() - 3), 6.0f, 6.0f);
        r.removeFromLeft(12);
    }
    g.setColour(textColourToUse ? *textColourToUse
                                : (isHighlighted ? juce::Colours::white : juce::Colour(Palette::kSilkWhite)));
    g.setFont(juce::FontOptions(12.5f));
    g.drawFittedText(text, r, juce::Justification::centredLeft, 1);
    if (hasSubMenu) {
        g.setColour(juce::Colour(Palette::kSilkSub));
        g.drawFittedText(">", area.reduced(8, 0), juce::Justification::centredRight, 1);
    }
    (void)shortcutKeyText;
    (void)icon;
}

// -----------------------------------------------------------------------------
// An1xButton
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
    auto b = getLocalBounds().toFloat().reduced(0.8f);
    const float cr = (style_ == Style::UtilityPill) ? 4.0f : 3.5f;

    juce::Colour topCol, botCol, borderCol, textCol;
    switch (style_) {
        case Style::UtilityPill:
            topCol    = active_ ? juce::Colour(0xFF1F5499) : juce::Colour(0xFF1D283B);
            botCol    = active_ ? juce::Colour(0xFF143A6E) : juce::Colour(0xFF111824);
            borderCol = active_ ? juce::Colour(Palette::kAccentCyan).withAlpha(0.75f)
                                : juce::Colour(0xFF42597E);
            textCol   = active_ ? juce::Colours::white : juce::Colour(Palette::kSilkWhite);
            break;
        case Style::AccentKey:
            topCol    = juce::Colour(0xFF28559B);
            botCol    = juce::Colour(0xFF19386B);
            borderCol = juce::Colour(0xFF5D8ED6);
            textCol   = juce::Colours::white;
            break;
        case Style::SceneKey:
            topCol    = juce::Colour(0xFF252D3B);
            botCol    = juce::Colour(0xFF151A24);
            borderCol = ledLit_ ? ledColour_.withAlpha(0.85f) : juce::Colour(0xFF4A5872);
            textCol   = juce::Colour(Palette::kSilkWhite);
            break;
        case Style::KeypadKey:
            topCol    = juce::Colour(0xFF262D38);
            botCol    = juce::Colour(0xFF161B23);
            borderCol = juce::Colour(0xFF485468);
            textCol   = juce::Colours::white;
            break;
        case Style::GroupKey:
        case Style::DarkKey:
        default:
            topCol    = juce::Colour(0xFF232B38);
            botCol    = juce::Colour(0xFF141922);
            borderCol = ledLit_ ? ledColour_.withAlpha(0.75f) : juce::Colour(0xFF445269);
            textCol   = juce::Colour(Palette::kSilkWhite);
            break;
    }

    if (pressed_) {
        topCol = botCol.darker(0.18f);
        botCol = botCol.darker(0.28f);
    } else if (hovered_) {
        topCol = topCol.brighter(0.12f);
        botCol = botCol.brighter(0.08f);
    }

    // Recessed drop shadow
    g.setColour(juce::Colours::black.withAlpha(0.5f));
    g.fillRoundedRectangle(b.translated(0.0f, 1.2f), cr);

    // Key body gradient
    g.setGradientFill(juce::ColourGradient(topCol, b.getX(), b.getY(), botCol, b.getX(), b.getBottom(), false));
    g.fillRoundedRectangle(b, cr);

    // Top specular highlight
    if (!pressed_) {
        g.setColour(juce::Colours::white.withAlpha(0.12f));
        g.drawHorizontalLine(int(b.getY() + 1.0f), b.getX() + 3.0f, b.getRight() - 3.0f);
    }

    // Border
    g.setColour(borderCol);
    g.drawRoundedRectangle(b, cr, 1.0f);

    // Optional integrated real Yamaha AN1x LED bar at top of key
    auto textArea = b.reduced(3.0f, 1.0f);
    if (hasLed_) {
        auto ledRect = juce::Rectangle<float>(b.getCentreX() - 7.5f, b.getY() + 3.5f, 15.0f, 3.6f);
        if (ledLit_) {
            g.setColour(ledColour_.withAlpha(0.32f));
            g.fillRoundedRectangle(ledRect.expanded(3.0f, 2.2f), 3.0f);
            g.setColour(ledColour_);
            g.fillRoundedRectangle(ledRect, 1.6f);
            g.setColour(juce::Colours::white.withAlpha(0.65f));
            g.fillRoundedRectangle(ledRect.reduced(3.5f, 1.0f), 1.0f);
        } else {
            g.setColour(juce::Colour(0xFF2B181C));
            g.fillRoundedRectangle(ledRect, 1.6f);
            g.setColour(juce::Colours::black.withAlpha(0.55f));
            g.drawRoundedRectangle(ledRect, 1.6f, 0.7f);
        }
        textArea.removeFromTop(8.0f);
    }

    if (pressed_) textArea.translate(0.0f, 0.8f);

    g.setColour(textCol);
    if (subLabel_.isNotEmpty()) {
        float h = textArea.getHeight();
        g.setFont(juce::FontOptions(style_ == Style::KeypadKey ? 13.0f : 10.5f, juce::Font::bold));
        g.drawFittedText(label_, textArea.withHeight(h * 0.58f).toNearestInt(), juce::Justification::centred, 1);
        g.setColour(juce::Colour(Palette::kSilkSub));
        g.setFont(juce::FontOptions(8.5f));
        g.drawFittedText(subLabel_, textArea.withTrimmedTop(h * 0.52f).toNearestInt(), juce::Justification::centred, 1);
    } else {
        float fontSz = (style_ == Style::KeypadKey) ? 13.0f
                     : (style_ == Style::UtilityPill) ? 10.5f
                     : (style_ == Style::SceneKey) ? 11.0f : 10.0f;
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
// WheelControl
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
    auto well = b.reduced(6.0f, 4.0f);

    // Recessed matte-black housing well
    g.setColour(juce::Colour(0xFF070A10));
    g.fillRoundedRectangle(well, 6.0f);
    g.setColour(juce::Colour(0xFF364B6E));
    g.drawRoundedRectangle(well, 6.0f, 1.0f);

    // Cylindrical wheel surface with 3D vertical shading
    auto wheel = well.reduced(5.0f, 5.0f);
    juce::ColourGradient cyl(juce::Colour(0xFF141820), wheel.getX(), wheel.getY(),
                             juce::Colour(0xFF141820), wheel.getX(), wheel.getBottom(), false);
    cyl.addColour(0.35, juce::Colour(0xFF394252));
    cyl.addColour(0.55, juce::Colour(0xFF282F3B));
    g.setGradientFill(cyl);
    g.fillRoundedRectangle(wheel, 4.0f);

    // Subtle molded horizontal grip ribs
    g.setColour(juce::Colours::black.withAlpha(0.32f));
    for (float ry = wheel.getY() + 6.0f; ry < wheel.getBottom() - 4.0f; ry += 5.0f) {
        g.drawHorizontalLine(int(ry), wheel.getX() + 2.0f, wheel.getRight() - 2.0f);
    }

    // Glowing position notch (center = 0 for Pitch, bottom = 0 for Mod)
    float normY = springReturn_ ? (0.5f - value_ * 0.42f) : (0.90f - value_ * 0.80f);
    float ny = wheel.getY() + normY * wheel.getHeight();
    auto notch = juce::Rectangle<float>(wheel.getX() + 3.0f, ny - 3.5f, wheel.getWidth() - 6.0f, 7.0f);
    g.setColour(juce::Colour(0xFF0A0D12));
    g.fillRoundedRectangle(notch, 2.0f);
    g.setColour(springReturn_ ? juce::Colour(Palette::kAccentAmber) : juce::Colour(Palette::kAccentCyan));
    g.fillRoundedRectangle(notch.reduced(2.0f, 2.0f), 1.5f);

    // Silk-screen label below wheel
    g.setColour(juce::Colour(Palette::kSilkSub));
    g.setFont(juce::FontOptions(9.5f, juce::Font::bold));
    g.drawFittedText(name_, labelArea.toNearestInt(), juce::Justification::centred, 1);
}

void WheelControl::mouseDown(const juce::MouseEvent& e) {
    dragStartVal_ = value_;
    dragStartY_   = float(e.y);
}

void WheelControl::mouseDrag(const juce::MouseEvent& e) {
    float dy = dragStartY_ - float(e.y);
    float rangePx = std::max(40.0f, float(getHeight()) * 0.65f);
    float delta = dy / rangePx;
    if (springReturn_) setValue(dragStartVal_ + delta * 2.0f, true);
    else               setValue(dragStartVal_ + delta, true);
}

void WheelControl::mouseUp(const juce::MouseEvent&) {
    if (springReturn_) {
        setValue(0.0f, true);
    }
}

void WheelControl::mouseDoubleClick(const juce::MouseEvent&) {
    setValue(0.0f, true);
}

// -----------------------------------------------------------------------------
// RibbonControl
// -----------------------------------------------------------------------------

RibbonControl::RibbonControl() {
    setMouseCursor(juce::MouseCursor::CrosshairCursor);
}

void RibbonControl::paint(juce::Graphics& g) {
    auto b = getLocalBounds().toFloat();
    auto labelArea = b.removeFromTop(14.0f);
    g.setColour(juce::Colour(Palette::kSilkSub));
    g.setFont(juce::FontOptions(9.0f, juce::Font::bold));
    g.drawFittedText("RIBBON (X / Z)", labelArea.toNearestInt(), juce::Justification::centred, 1);

    auto pad = b.reduced(2.0f, 2.0f);
    g.setColour(juce::Colour(0xFF0A0E16));
    g.fillRoundedRectangle(pad, 5.0f);
    g.setColour(touched_ ? juce::Colour(Palette::kAccentCyan) : juce::Colour(0xFF3E5780));
    g.drawRoundedRectangle(pad, 5.0f, 1.1f);

    auto inner = pad.reduced(6.0f, 6.0f);
    // Subtle capacitive guide ticks along top & bottom edges (clean center lane for label)
    g.setColour(juce::Colour(Palette::kSilkWhite).withAlpha(0.22f));
    for (int i = 0; i <= 8; ++i) {
        float tx = inner.getX() + (float(i) / 8.0f) * inner.getWidth();
        float tickH = (i == 4) ? 12.0f : 7.0f;
        g.drawLine(tx, inner.getY(), tx, inner.getY() + tickH, i == 4 ? 1.2f : 0.8f);
        g.drawLine(tx, inner.getBottom() - tickH, tx, inner.getBottom(), i == 4 ? 1.2f : 0.8f);
    }

    if (touched_) {
        float px = inner.getX() + xPos_ * inner.getWidth();
        float glowW = 8.0f + zPos_ * 14.0f;
        g.setColour(juce::Colour(Palette::kAccentCyan).withAlpha(0.28f + zPos_ * 0.35f));
        g.fillRoundedRectangle(px - glowW * 0.5f, inner.getY(), glowW, inner.getHeight(), 3.0f);
        g.setColour(juce::Colours::white);
        g.fillRect(px - 1.2f, inner.getY(), 2.4f, inner.getHeight());
    } else {
        g.setColour(juce::Colour(Palette::kSilkSub).withAlpha(0.55f));
        g.setFont(juce::FontOptions(8.8f, juce::Font::bold));
        g.drawFittedText("TOUCH & SLIDE", inner.toNearestInt(), juce::Justification::centred, 1);
    }
}

void RibbonControl::updateFromMouse(const juce::MouseEvent& e) {
    auto inner = getLocalBounds().toFloat().withTrimmedTop(16.0f).reduced(7.0f, 7.0f);
    xPos_ = std::clamp((float(e.x) - inner.getX()) / std::max(1.0f, inner.getWidth()), 0.0f, 1.0f);
    // Vertical position inside the strip simulates Z-axis finger pressure!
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
