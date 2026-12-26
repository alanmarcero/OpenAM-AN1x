/* SPDX-License-Identifier: MPL-2.0 */
#include "AN1xLook.h"
#include "AN1xFonts.h"
#include <algorithm>
#include <cmath>

namespace an1xui {

namespace {

struct An1xTypefaceCache final : private juce::DeletedAtShutdown {
    juce::Typeface::Ptr condensed = juce::Typeface::createSystemTypefaceFor(
        an1xfonts::ArchivoCondensedBold_ttf,
        an1xfonts::ArchivoCondensedBold_ttfSize);
    juce::Typeface::Ptr semiCondensed = juce::Typeface::createSystemTypefaceFor(
        an1xfonts::ArchivoSemiCondensedBold_ttf,
        an1xfonts::ArchivoSemiCondensedBold_ttfSize);

    ~An1xTypefaceCache() override { instance_ = nullptr; }

    static const An1xTypefaceCache& get() {
        if (instance_ == nullptr)
            instance_ = new An1xTypefaceCache();
        return *instance_;
    }

private:
    static inline An1xTypefaceCache* instance_ = nullptr;
};

juce::Typeface::Ptr getCondensedTypeface() { return An1xTypefaceCache::get().condensed; }
juce::Typeface::Ptr getSemiCondensedTypeface() { return An1xTypefaceCache::get().semiCondensed; }

struct EditMenuRowSpec {
    const char* category;
    uint32_t catCol;
    const char* label;
};

static constexpr std::array<EditMenuRowSpec, 6> kEditMenuRows = {{
    { "VOICE", Palette::kBandTeal,   "SCENE SETUP" },
    { "VOICE", Palette::kBandTeal,   "COMMON"      },
    { "VOICE", Palette::kBandTeal,   "FREE EG"     },
    { "VOICE", Palette::kBandTeal,   "ARPEGGIO/SEQ" },
    { "SEQ",   Palette::kLogoGoldHi, "EDIT / SETUP" },
    { "UTILITY", Palette::kSilkMuted, "SETUP"      },
}};

} // namespace

juce::Font fontCondensed(float heightPx) {
    return juce::Font(juce::FontOptions(getCondensedTypeface()).withHeight(heightPx));
}

juce::Font fontSemiCondensed(float heightPx) {
    return juce::Font(juce::FontOptions(getSemiCondensedTypeface()).withHeight(heightPx));
}

void drawRoundLed(juce::Graphics& g, float cx, float cy, float r,
                  juce::Colour col, bool lit, float intensity) {
    // Countersunk dark bezel collar
    g.setColour(juce::Colour(0xFF090C11));
    g.fillEllipse(cx - r - 1.1f, cy - r - 1.1f, (r + 1.1f) * 2.0f, (r + 1.1f) * 2.0f);

    if (!lit) {
        juce::ColourGradient offGrad(col.darker(0.82f).withSaturation(0.32f), cx - r * 0.4f, cy - r * 0.5f,
                                     juce::Colour(0xFF14181F), cx + r * 0.5f, cy + r * 0.6f, false);
        g.setGradientFill(offGrad);
        g.fillEllipse(cx - r, cy - r, r * 2.0f, r * 2.0f);
        g.setColour(juce::Colours::white.withAlpha(0.14f));
        g.fillEllipse(cx - r * 0.45f, cy - r * 0.52f, r * 0.55f, r * 0.42f);
        return;
    }

    const float a = std::clamp(intensity, 0.35f, 1.0f);
    g.setColour(col.withAlpha(0.18f * a));
    g.fillEllipse(cx - r * 2.3f, cy - r * 2.3f, r * 4.6f, r * 4.6f);
    g.setColour(col.withAlpha(0.42f * a));
    g.fillEllipse(cx - r * 1.45f, cy - r * 1.45f, r * 2.9f, r * 2.9f);

    juce::ColourGradient core(col.brighter(0.25f).withAlpha(a), cx - r * 0.25f, cy - r * 0.3f,
                              col.darker(0.30f).withAlpha(a), cx + r * 0.6f, cy + r * 0.7f, false);
    g.setGradientFill(core);
    g.fillEllipse(cx - r, cy - r, r * 2.0f, r * 2.0f);

    g.setColour(juce::Colours::white.withAlpha(0.82f * a));
    g.fillEllipse(cx - r * 0.38f, cy - r * 0.45f, r * 0.58f, r * 0.45f);
}

void drawAn1xKnob(juce::Graphics& g, juce::Rectangle<float> bounds,
                  float angleRad, bool highlighted, bool drawTicks) {
    const float radius = std::min(bounds.getWidth(), bounds.getHeight()) * 0.5f;
    const float cx = bounds.getCentreX();
    const float cy = bounds.getCentreY();

    if (drawTicks) {
        const float startA = -2.3561945f;
        const float endA   =  2.3561945f;
        for (int i = 0; i < 11; ++i) {
            const float frac = float(i) / 10.0f;
            const float a = startA + frac * (endA - startA);
            const bool major = (i == 0 || i == 5 || i == 10);
            const float r0 = radius * (major ? 0.80f : 0.86f);
            const float r1 = radius * 0.98f;
            g.setColour(juce::Colour(Palette::kSilkWhite).withAlpha(major ? 0.72f : 0.36f));
            g.drawLine(cx + std::sin(a) * r0, cy - std::cos(a) * r0,
                       cx + std::sin(a) * r1, cy - std::cos(a) * r1, major ? 1.25f : 0.85f);
        }
    }

    const float baseR = radius * (drawTicks ? 0.72f : 0.84f);

    // Multi-pass cast shadow grounded toward lower-right
    g.setColour(juce::Colours::black.withAlpha(0.32f));
    g.fillEllipse(cx - baseR + 2.2f, cy - baseR + 4.2f, baseR * 2.0f, baseR * 2.0f);
    g.setColour(juce::Colours::black.withAlpha(0.54f));
    g.fillEllipse(cx - baseR + 0.9f, cy - baseR + 2.1f, baseR * 2.0f, baseR * 2.0f);

    // Flared matte-black ABS base skirt with subtle molded knurling
    juce::ColourGradient skirt(juce::Colour(0xFF39404D), cx - baseR * 0.45f, cy - baseR * 0.88f,
                               juce::Colour(0xFF090B0F), cx + baseR * 0.55f, cy + baseR * 0.90f, false);
    skirt.addColour(0.45, juce::Colour(0xFF1D222B));
    g.setGradientFill(skirt);
    g.fillEllipse(cx - baseR, cy - baseR, baseR * 2.0f, baseR * 2.0f);

    constexpr int kFlutes = 24;
    for (int i = 0; i < kFlutes; ++i) {
        const float fa = angleRad + (float(i) / float(kFlutes)) * juce::MathConstants<float>::twoPi;
        const float r0 = baseR * 0.80f;
        const float r1 = baseR * 0.97f;
        g.setColour(juce::Colours::black.withAlpha(0.26f));
        g.drawLine(cx + std::sin(fa) * r0, cy - std::cos(fa) * r0,
                   cx + std::sin(fa) * r1, cy - std::cos(fa) * r1, 0.9f);
    }

    // Subtle rim bevel (brightens gently on hover/drag for tactile DAW feedback)
    g.setColour(highlighted ? juce::Colour(Palette::kLogoGoldHi).withAlpha(0.85f)
                            : juce::Colours::white.withAlpha(0.20f));
    g.drawEllipse(cx - baseR + 0.5f, cy - baseR + 0.5f, (baseR - 0.5f) * 2.0f, (baseR - 0.5f) * 2.0f, 0.9f);

    // Inner tapered cylindrical barrel
    const float capR = baseR * 0.76f;
    juce::ColourGradient barrel(juce::Colour(0xFF313742), cx - capR * 0.42f, cy - capR * 0.78f,
                                juce::Colour(0xFF0D1016), cx + capR * 0.48f, cy + capR * 0.88f, false);
    g.setGradientFill(barrel);
    g.fillEllipse(cx - capR, cy - capR, capR * 2.0f, capR * 2.0f);

    g.setColour(juce::Colours::black.withAlpha(0.65f));
    g.drawEllipse(cx - capR, cy - capR, capR * 2.0f, capR * 2.0f, 0.85f);

    // Sculpted pinched pointer ridge with split two-plane 3D directional lighting
    const float sinA = std::sin(angleRad);
    const float cosA = std::cos(angleRad);
    const float perpX = cosA;
    const float perpY = sinA;

    const float backR  = capR * 0.46f;
    const float noseR  = baseR * 0.93f;
    const float backW  = capR * 0.38f;
    const float noseW  = capR * 0.14f;

    const float bx = cx - sinA * backR;
    const float by = cy + cosA * backR;
    const float nx = cx + sinA * noseR;
    const float ny = cy - cosA * noseR;

    juce::Path finFull;
    finFull.startNewSubPath(bx - perpX * backW, by - perpY * backW);
    finFull.lineTo(nx - perpX * noseW, ny - perpY * noseW);
    finFull.lineTo(nx + perpX * noseW, ny + perpY * noseW);
    finFull.lineTo(bx + perpX * backW, by + perpY * backW);
    finFull.closeSubPath();

    // Soft shadow under raised pointer fin
    g.setColour(juce::Colours::black.withAlpha(0.50f));
    g.fillPath(finFull, juce::AffineTransform::translation(0.9f, 1.5f));

    // Left sunlit facet & right shaded facet of tapered pointer crest
    juce::Path finLeft;
    finLeft.startNewSubPath(bx, by);
    finLeft.lineTo(nx, ny);
    finLeft.lineTo(nx - perpX * noseW, ny - perpY * noseW);
    finLeft.lineTo(bx - perpX * backW, by - perpY * backW);
    finLeft.closeSubPath();

    juce::Path finRight;
    finRight.startNewSubPath(bx, by);
    finRight.lineTo(nx, ny);
    finRight.lineTo(nx + perpX * noseW, ny + perpY * noseW);
    finRight.lineTo(bx + perpX * backW, by + perpY * backW);
    finRight.closeSubPath();

    g.setColour(juce::Colour(0xFF424A58));
    g.fillPath(finLeft);
    g.setColour(juce::Colour(0xFF191D26));
    g.fillPath(finRight);

    g.setColour(juce::Colours::white.withAlpha(0.18f));
    g.strokePath(finFull, juce::PathStrokeType(0.75f));

    // Crisp painted white indicator stripe down pointer crest
    const float p0 = capR * 0.06f;
    const float p1 = baseR * 0.89f;
    const float x0 = cx + sinA * p0;
    const float y0 = cy - cosA * p0;
    const float x1 = cx + sinA * p1;
    const float y1 = cy - cosA * p1;
    g.setColour(juce::Colour(0xFFF6F8FC));
    g.drawLine(x0, y0, x1, y1, std::max(1.9f, baseR * 0.11f));
}

// -----------------------------------------------------------------------------
// AN1xLookAndFeel
// -----------------------------------------------------------------------------

AN1xLookAndFeel::AN1xLookAndFeel() {
    setColour(juce::PopupMenu::backgroundColourId, juce::Colour(0xFF141B26));
    setColour(juce::PopupMenu::headerTextColourId, juce::Colour(Palette::kLogoGoldHi));
    setColour(juce::PopupMenu::textColourId, juce::Colour(Palette::kSilkWhite));
    setColour(juce::PopupMenu::highlightedBackgroundColourId, juce::Colour(0xFF28558C));
    setColour(juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
}

void AN1xLookAndFeel::drawRotarySlider(juce::Graphics& g, int x, int y, int width, int height,
                                       float sliderPos, float startAngle, float endAngle,
                                       juce::Slider& slider) {
    const auto bounds = juce::Rectangle<float>(float(x), float(y), float(width), float(height)).reduced(1.0f);
    const float angle = startAngle + sliderPos * (endAngle - startAngle);
    const bool drawTicks = static_cast<bool>(slider.getProperties().getWithDefault("drawTicks", false));
    drawAn1xKnob(g, bounds, angle, slider.isMouseOverOrDragging(), drawTicks);
}

void AN1xLookAndFeel::drawPopupMenuBackground(juce::Graphics& g, int width, int height) {
    g.fillAll(juce::Colour(0xFF121822));
    g.setColour(juce::Colour(Palette::kBandTeal).withAlpha(0.55f));
    g.drawRect(0, 0, width, height, 1);
}

void AN1xLookAndFeel::drawPopupMenuItem(juce::Graphics& g, const juce::Rectangle<int>& area,
                                        bool isSeparator, bool isActive, bool isHighlighted,
                                        bool isTicked, bool hasSubMenu, const juce::String& text,
                                        const juce::String& shortcutKeyText, const juce::Drawable* icon,
                                        const juce::Colour* textColourToUse) {
    if (isSeparator) {
        g.setColour(juce::Colours::white.withAlpha(0.14f));
        g.fillRect(area.reduced(8, 0).withHeight(1).withY(area.getCentreY()));
        return;
    }
    if (isHighlighted && isActive) {
        g.setColour(juce::Colour(0xFF2A5894));
        g.fillRoundedRectangle(area.reduced(3, 1).toFloat(), 3.0f);
    }
    auto r = area.reduced(10, 0);
    if (isTicked) {
        g.setColour(juce::Colour(Palette::kBandTeal));
        g.fillEllipse(float(r.getX()), float(r.getCentreY() - 3), 6.0f, 6.0f);
        r.removeFromLeft(12);
    }
    if (hasSubMenu) {
        r.removeFromRight(14);
    }
    g.setColour(textColourToUse ? *textColourToUse
                                : (isHighlighted ? juce::Colours::white : juce::Colour(Palette::kSilkWhite)));
    g.setFont(fontSemiCondensed(13.0f));
    g.drawFittedText(text, r, juce::Justification::centredLeft, 1);
    if (hasSubMenu) {
        g.setColour(juce::Colour(Palette::kSilkMuted));
        g.drawFittedText(">", area.reduced(8, 0), juce::Justification::centredRight, 1);
    }
    (void)shortcutKeyText;
    (void)icon;
}

// -----------------------------------------------------------------------------
// An1xButton
// -----------------------------------------------------------------------------

An1xButton::An1xButton(const juce::String& label, Style style)
    : label_(label), style_(style) {
    setMouseCursor(juce::MouseCursor::PointingHandCursor);
}

An1xButton::~An1xButton() {
    if ((pressed_ || latched_) && onStateChange) {
        pressed_ = false;
        latched_ = false;
        onStateChange(false);
    }
}

void An1xButton::setLatched(bool latched, bool notify) {
    if (latched_ == latched) return;
    latched_ = latched;
    pressed_ = false;
    repaint();
    if (notify && onStateChange) onStateChange(latched_);
}

void An1xButton::setLabel(const juce::String& text) {
    if (label_ == text) return;
    label_ = text;
    repaint();
}

void An1xButton::setLedLit(bool lit) {
    if (ledLit_ == lit) return;
    ledLit_ = lit;
    repaint();
}

void An1xButton::setActive(bool active) {
    if (active_ == active) return;
    active_ = active;
    repaint();
}

void An1xButton::setPromptHighlight(bool prompt) {
    if (prompt_ == prompt) return;
    prompt_ = prompt;
    repaint();
}

void An1xButton::paint(juce::Graphics& g) {
    const auto outer = getLocalBounds().toFloat();

    if (style_ == Style::GroupTile) {
        // Color-coded AN1x Knob Parameter Group tile with left red LED + tactile cap
        const auto tile = outer.reduced(0.5f);
        g.setColour(tileBg_);
        g.fillRoundedRectangle(tile, 3.0f);

        // Subtle dark border on white/gold/teal tiles, crisp light hairline on dark row
        const bool isDarkTile = (tileBg_.getPerceivedBrightness() < 0.25f);
        g.setColour(ledLit_ ? juce::Colours::white.withAlpha(0.88f)
                            : (isDarkTile ? juce::Colours::white.withAlpha(0.28f)
                                          : juce::Colours::black.withAlpha(0.32f)));
        g.drawRoundedRectangle(tile, 3.0f, ledLit_ ? 1.25f : 0.85f);

        // Left round crimson LED jewel
        const float ledCx = tile.getX() + 9.5f;
        const float ledCy = tile.getCentreY();
        drawRoundLed(g, ledCx, ledCy, 3.6f, juce::Colour(Palette::kLedRed), ledLit_, 1.0f);

        // Tactile pill button cap recessed cleanly on the right of the LED
        auto well = tile.withTrimmedLeft(17.5f).reduced(2.0f, 4.0f);
        g.setColour(juce::Colour(0xFF090C11));
        g.fillRoundedRectangle(well, 3.0f);
        g.setColour(juce::Colours::white.withAlpha(isDarkTile ? 0.16f : 0.25f));
        g.drawHorizontalLine(int(well.getBottom() - 0.5f), well.getX() + 2.0f, well.getRight() - 2.0f);

        auto cap = well.reduced(1.3f, 1.3f);
        if (pressed_) cap.translate(0.0f, 0.7f);

        juce::Colour capTop = hovered_ ? tileBg_.brighter(0.28f) : tileBg_.brighter(0.16f);
        juce::Colour capBot = tileBg_.darker(0.32f);
        if (isDarkTile) {
            capTop = hovered_ ? juce::Colour(0xFF3A4356) : juce::Colour(0xFF2B3445);
            capBot = juce::Colour(0xFF10141C);
        }
        if (pressed_) {
            capTop = capBot.darker(0.10f);
            capBot = capBot.darker(0.25f);
        }

        juce::ColourGradient capGrad(capTop, cap.getX(), cap.getY(),
                                     capBot, cap.getX(), cap.getBottom(), false);
        g.setGradientFill(capGrad);
        g.fillRoundedRectangle(cap, 2.2f);

        if (!pressed_) {
            g.setColour(juce::Colours::white.withAlpha(isDarkTile ? 0.30f : 0.55f));
            g.drawHorizontalLine(int(cap.getY() + 0.8f), cap.getX() + 2.0f, cap.getRight() - 2.0f);
        }
        g.setColour(juce::Colours::black.withAlpha(0.45f));
        g.drawRoundedRectangle(cap, 2.2f, 0.8f);

        g.setColour(tileInk_);
        g.setFont(fontCondensed(10.0f));
        g.drawFittedText(label_, cap.reduced(2.0f, 0.0f).toNearestInt(), juce::Justification::centred, 1);
        return;
    }

    if (style_ == Style::CtrlPill) {
        auto b = outer.reduced(0.5f);
        if (pressed_) b.translate(0.0f, 0.5f);
        const juce::Colour fill = active_  ? juce::Colour(0xFF205A55)
                                : hovered_ ? juce::Colour(0xFF334C78)
                                           : juce::Colour(0xFF1E3254);
        g.setColour(fill);
        g.fillRoundedRectangle(b, 2.5f);
        g.setColour(active_ ? juce::Colour(Palette::kBandTeal)
                            : (hovered_ ? juce::Colour(Palette::kSilkWhite).withAlpha(0.75f)
                                        : juce::Colour(Palette::kSilkMuted).withAlpha(0.45f)));
        g.drawRoundedRectangle(b, 2.5f, 0.85f);
        g.setColour(active_ ? juce::Colours::white : juce::Colour(Palette::kSilkWhite).withAlpha(0.90f));
        g.setFont(fontCondensed(8.2f));
        g.drawFittedText(label_, b.toNearestInt(), juce::Justification::centred, 1);
        return;
    }

    if (style_ == Style::KeypadPill || style_ == Style::ScenePill ||
        style_ == Style::PerfPill || style_ == Style::PerfPillSilver) {
        const bool down = pressed_ || latched_;
        // Recessed hardware cutout well + sculpted horizontal pill keycap
        const float cr = (style_ == Style::KeypadPill) ? 3.5f : 3.0f;
        g.setColour(juce::Colour(0xFF0A0E17));
        g.fillRoundedRectangle(outer, cr + 1.0f);
        g.setColour(juce::Colours::white.withAlpha(0.14f));
        g.drawHorizontalLine(int(outer.getBottom() - 0.5f), outer.getX() + 2.5f, outer.getRight() - 2.5f);

        auto cap = outer.reduced(1.4f, 1.3f);
        if (down) cap.translate(0.0f, 0.8f);

        const bool isSilver = (style_ == Style::KeypadPill || style_ == Style::PerfPillSilver);
        juce::Colour topCol = isSilver ? juce::Colour(0xFFBCC6D4) : juce::Colour(0xFF626F82);
        juce::Colour midCol = isSilver ? juce::Colour(0xFF939FAE) : juce::Colour(0xFF475365);
        juce::Colour botCol = isSilver ? juce::Colour(0xFF667180) : juce::Colour(0xFF2B3442);

        if (hovered_ && !down) {
            topCol = topCol.brighter(0.12f);
            midCol = midCol.brighter(0.09f);
        }
        if (down) {
            topCol = midCol.darker(0.18f);
            midCol = botCol.darker(0.12f);
            botCol = botCol.darker(0.28f);
        }

        juce::ColourGradient grad(topCol, cap.getX(), cap.getY(), botCol, cap.getX(), cap.getBottom(), false);
        grad.addColour(0.45, midCol);
        g.setGradientFill(grad);
        g.fillRoundedRectangle(cap, cr);

        if (!down) {
            g.setColour(juce::Colours::white.withAlpha(isSilver ? 0.55f : 0.28f));
            g.drawHorizontalLine(int(cap.getY() + 1.0f), cap.getX() + 2.5f, cap.getRight() - 2.5f);
        }

        g.setColour(latched_ ? juce::Colour(Palette::kLedAmber) : juce::Colours::black.withAlpha(0.55f));
        g.drawRoundedRectangle(cap, cr, latched_ ? 1.25f : 0.85f);

        if (label_.isNotEmpty()) {
            g.setColour(isSilver ? juce::Colour(0xFF101822) : juce::Colour(Palette::kSilkWhite));
            g.setFont(fontSemiCondensed(isSilver ? 13.0f : 10.2f));
            g.drawFittedText(label_, cap.reduced(2.0f, 0.0f).toNearestInt(), juce::Justification::centred, 1);
        }
        return;
    }

    // Top studio bar switches (UtilitySwitch, ScalePill, NavArrow)
    const float cr = 3.5f;
    auto b = outer.reduced(0.5f);
    if (pressed_) b.translate(0.0f, 0.6f);

    juce::Colour topCol = active_ ? juce::Colour(0xFF226966)
                        : prompt_ ? juce::Colour(0xFF6C5424)
                                  : juce::Colour(0xFF282E3A);
    juce::Colour botCol = active_ ? juce::Colour(0xFF144242)
                        : prompt_ ? juce::Colour(0xFF443314)
                                  : juce::Colour(0xFF181C24);
    if (style_ == Style::ScalePill && active_) {
        topCol = juce::Colour(0xFF33558C);
        botCol = juce::Colour(0xFF203A64);
    }
    if (hovered_ && !pressed_) {
        topCol = topCol.brighter(0.14f);
        botCol = botCol.brighter(0.10f);
    }
    if (pressed_) {
        topCol = botCol.darker(0.12f);
        botCol = botCol.darker(0.22f);
    }

    juce::ColourGradient grad(topCol, b.getX(), b.getY(), botCol, b.getX(), b.getBottom(), false);
    g.setGradientFill(grad);
    g.fillRoundedRectangle(b, cr);

    const juce::Colour borderCol = active_
        ? juce::Colour(style_ == Style::ScalePill ? Palette::kSilkMuted : Palette::kBandTeal).withAlpha(0.85f)
        : (prompt_ ? juce::Colour(Palette::kLedAmber).withAlpha(0.92f)
                   : juce::Colour(0xFF424B5C));
    g.setColour(borderCol);
    g.drawRoundedRectangle(b, cr, 0.9f);

    g.setColour((active_ || prompt_) ? juce::Colours::white : juce::Colour(Palette::kSilkWhite).withAlpha(0.90f));
    const float fSz = (style_ == Style::NavArrow) ? 12.0f
                    : (style_ == Style::ScalePill) ? 9.5f : 10.5f;
    g.setFont(fontSemiCondensed(fSz));
    g.drawFittedText(label_, b.reduced(2.0f, 0.0f).toNearestInt(), juce::Justification::centred, 1);
}

void An1xButton::mouseDown(const juce::MouseEvent& e) {
    if (e.mods.isPopupMenu() || e.mods.isAltDown() || e.mods.isMiddleButtonDown()) {
        if ((e.mods.isPopupMenu() || e.mods.isAltDown()) && onRightClick)
            onRightClick();
        return;
    }
    if (holdable_ && e.mods.isShiftDown()) {
        setLatched(!latched_, true);
        return;
    }
    if (latched_) {
        setLatched(false, true);
        return;
    }
    pressed_ = true;
    repaint();
    if (onStateChange) onStateChange(true);
}

void An1xButton::mouseUp(const juce::MouseEvent& e) {
    if (e.mods.isRightButtonDown() && !e.mods.isLeftButtonDown())
        return;
    const bool wasPressed = pressed_;
    pressed_ = false;
    repaint();
    if (!wasPressed) return;
    if (onStateChange) onStateChange(false);
    if (onClick && getLocalBounds().contains(e.getPosition())) onClick();
}

// -----------------------------------------------------------------------------
// EditRotaryControl (6-Position Teardrop Rotary Selector + Menu Leader Lines)
// -----------------------------------------------------------------------------

EditRotaryControl::EditRotaryControl() {
    setMouseCursor(juce::MouseCursor::PointingHandCursor);
    setTooltip("6-Position AN1x Edit Rotary Switch (click a menu row or scroll dial)");
}

void EditRotaryControl::setSelectedIndex(int idx, bool notify) {
    const int clamped = std::clamp(idx, 0, 5);
    if (selectedIndex_ == clamped && !notify) return;
    selectedIndex_ = clamped;
    repaint();
    if (notify && onSelect) onSelect(selectedIndex_);
}

juce::Rectangle<float> EditRotaryControl::getDialRect() const {
    const float h = float(getHeight());
    return { 4.0f, (h - 46.0f) * 0.5f, 46.0f, 46.0f };
}

juce::Rectangle<float> EditRotaryControl::getRowRect(int idx) const {
    const float rowH = float(getHeight()) / 6.0f;
    return { 76.0f, float(idx) * rowH, float(getWidth()) - 78.0f, rowH };
}

int EditRotaryControl::hitTestRow(juce::Point<float> p) const {
    for (int i = 0; i < 6; ++i) {
        if (getRowRect(i).expanded(4.0f, 0.0f).contains(p)) return i;
    }
    return -1;
}

void EditRotaryControl::paint(juce::Graphics& g) {
    const auto dial = getDialRect();
    const float cx = dial.getCentreX();
    const float cy = dial.getCentreY();

    // 6-position fan angles pointing cleanly toward the 6 right-hand menu rows
    static constexpr float kAngles[6] = { 0.44f, 0.88f, 1.32f, 1.82f, 2.26f, 2.70f };
    static constexpr float kElbowX[6] = { 55.0f, 61.0f, 65.0f, 65.0f, 61.0f, 55.0f };
    const float activeAngle = kAngles[size_t(selectedIndex_)];

    // Non-crossing silkscreen leader traces from dial arc detents to each menu row
    for (int i = 0; i < 6; ++i) {
        const auto row = getRowRect(i);
        const bool sel = (i == selectedIndex_);
        const bool hov = (i == hoverIndex_);
        const float a  = kAngles[size_t(i)];
        const float px = cx + std::sin(a) * 26.5f;
        const float py = cy - std::cos(a) * 26.5f;
        const float elbowX = kElbowX[size_t(i)];
        const float targetY = row.getCentreY();

        juce::Path trace;
        trace.startNewSubPath(px, py);
        trace.lineTo(elbowX, targetY);
        trace.lineTo(row.getX() - 4.0f, targetY);

        g.setColour(sel ? juce::Colour(Palette::kLogoGoldHi)
                        : (hov ? juce::Colour(Palette::kSilkWhite).withAlpha(0.75f)
                               : juce::Colour(Palette::kSilkMuted).withAlpha(0.40f)));
        g.strokePath(trace, juce::PathStrokeType(sel ? 1.35f : 0.85f));

        // Detent dot at dial arc + target dot before menu label
        g.fillEllipse(px - 1.5f, py - 1.5f, 3.0f, 3.0f);
        g.fillEllipse(row.getX() - 6.0f, targetY - 1.8f, 3.6f, 3.6f);

        if (sel) {
            g.setColour(juce::Colour(Palette::kLogoGoldHi).withAlpha(0.16f));
            g.fillRoundedRectangle(row.reduced(0.0f, 1.0f), 2.5f);
        }

        const auto& spec = kEditMenuRows[size_t(i)];
        const auto catArea = row.withWidth(32.0f).reduced(2.0f, 0.0f);
        const auto lblArea = row.withTrimmedLeft(33.0f).reduced(2.0f, 0.0f);

        g.setColour(juce::Colour(spec.catCol).withAlpha(sel ? 1.0f : 0.78f));
        g.setFont(fontCondensed(8.2f));
        g.drawFittedText(spec.category, catArea.toNearestInt(), juce::Justification::centredLeft, 1);

        g.setColour(sel ? juce::Colour(Palette::kLogoGoldHi)
                        : (hov ? juce::Colours::white : juce::Colour(Palette::kSilkWhite).withAlpha(0.88f)));
        g.setFont(fontCondensed(9.8f));
        g.drawFittedText(spec.label, lblArea.toNearestInt(), juce::Justification::centredLeft, 1);
    }

    // Authentic AN1x teardrop pointer knob
    drawAn1xKnob(g, dial, activeAngle, hoverIndex_ >= 0, false);
}

void EditRotaryControl::mouseDown(const juce::MouseEvent& e) {
    if (e.mods.isPopupMenu() || e.mods.isAltDown() || e.mods.isMiddleButtonDown())
        return;
    const int row = hitTestRow(e.position);
    if (row >= 0) {
        setSelectedIndex(row, true);
        return;
    }
    if (getDialRect().expanded(6.0f).contains(e.position)) {
        setSelectedIndex((selectedIndex_ + 1) % 6, true);
    }
}

void EditRotaryControl::mouseMove(const juce::MouseEvent& e) {
    const int row = hitTestRow(e.position);
    if (row == hoverIndex_) return;
    hoverIndex_ = row;
    repaint();
}

void EditRotaryControl::mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& wheel) {
    if (!scrollWheelEnabled_ || std::fabs(wheel.deltaY) < 0.01f) return;
    const int dir = (wheel.deltaY > 0.0f) ? -1 : 1;
    setSelectedIndex(std::clamp(selectedIndex_ + dir, 0, 5), true);
}

// -----------------------------------------------------------------------------
// WheelControl (Authentic 1997 AN1x Recessed Ribbed Pitch / Mod Wheel)
// -----------------------------------------------------------------------------

WheelControl::WheelControl(const juce::String& name, bool springReturn)
    : name_(name), springReturn_(springReturn), value_(0.0f) {
    setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
}

WheelControl::~WheelControl() {
    if (springReturn_ && std::fabs(value_) > 1e-4f && onChange) {
        value_ = 0.0f;
        onChange(0.0f);
    }
}

void WheelControl::setValue(float v, bool notify) {
    const float clamped = springReturn_ ? std::clamp(v, -1.0f, 1.0f) : std::clamp(v, 0.0f, 1.0f);
    if (std::fabs(clamped - value_) <= 1e-4f) return;
    value_ = clamped;
    repaint();
    if (notify && onChange) onChange(value_);
}

void WheelControl::paint(juce::Graphics& g) {
    auto b = getLocalBounds().toFloat();
    const auto labelArea = b.removeFromBottom(18.0f);

    // Sturdy authentic 1997 AN1x cylindrical wheel slot centered horizontally
    const float slotW = std::min(34.0f, b.getWidth() - 8.0f);
    const auto slotOuter = juce::Rectangle<float>(b.getCentreX() - slotW * 0.5f, b.getY() + 5.0f,
                                                  slotW, b.getHeight() - 11.0f);

    // Molded bevel recess cut into the matte-blue cheek deck
    g.setColour(juce::Colour(0xFF13223E));
    g.fillRoundedRectangle(slotOuter.expanded(3.2f), 4.2f);
    g.setColour(juce::Colours::white.withAlpha(0.18f));
    g.drawHorizontalLine(int(slotOuter.getBottom() + 2.8f), slotOuter.getX() - 2.0f, slotOuter.getRight() + 2.0f);
    g.drawVerticalLine(int(slotOuter.getRight() + 2.8f), slotOuter.getY() - 2.0f, slotOuter.getBottom() + 2.0f);
    g.setColour(juce::Colours::black.withAlpha(0.68f));
    g.fillRoundedRectangle(slotOuter.expanded(1.2f), 2.8f);

    // Deep pitch-black slot cavity
    g.setColour(juce::Colour(0xFF04060A));
    g.fillRoundedRectangle(slotOuter, 2.2f);

    // Cylindrical matte-black rubberized wheel inside slot with realistic studio crown sheen
    const auto wheel = slotOuter.reduced(2.2f, 2.0f);
    juce::ColourGradient cyl(juce::Colour(0xFF080A0F), wheel.getX(), wheel.getY(),
                             juce::Colour(0xFF07090E), wheel.getX(), wheel.getBottom(), false);
    cyl.addColour(0.14, juce::Colour(0xFF282E3A));
    cyl.addColour(0.32, juce::Colour(0xFF4C5566));
    cyl.addColour(0.48, juce::Colour(0xFF323947));
    cyl.addColour(0.84, juce::Colour(0xFF171B24));
    g.setGradientFill(cyl);
    g.fillRoundedRectangle(wheel, 1.8f);

    // Left/right flank curvature so wheel reads as a solid rounded disc
    juce::ColourGradient flank(juce::Colours::black.withAlpha(0.56f), wheel.getX(), wheel.getCentreY(),
                               juce::Colours::black.withAlpha(0.56f), wheel.getRight(), wheel.getCentreY(), false);
    flank.addColour(0.20, juce::Colours::white.withAlpha(0.08f));
    flank.addColour(0.50, juce::Colours::transparentBlack);
    flank.addColour(0.80, juce::Colours::white.withAlpha(0.05f));
    g.setGradientFill(flank);
    g.fillRoundedRectangle(wheel, 1.8f);

    // Perspective-foreshortened molded horizontal grip ribs rotating with value_
    const float angleOffset = springReturn_ ? (-value_ * 0.55f) : ((0.5f - value_) * 0.72f);
    constexpr int kRibs = 28;
    for (int i = -kRibs / 2; i <= kRibs / 2; ++i) {
        const float theta = float(i) * 0.115f + angleOffset;
        if (theta < -1.38f || theta > 1.38f) continue;
        const float normY = 0.5f + 0.49f * std::sin(theta);
        const float ry = wheel.getY() + normY * wheel.getHeight();
        const float vis = std::cos(theta);
        g.setColour(juce::Colours::black.withAlpha(0.40f * vis));
        g.drawHorizontalLine(int(ry), wheel.getX() + 1.0f, wheel.getRight() - 1.0f);
        g.setColour(juce::Colours::white.withAlpha(0.09f * vis));
        g.drawHorizontalLine(int(ry + 1.0f), wheel.getX() + 1.5f, wheel.getRight() - 1.5f);
    }

    // Authentic sculpted concave thumb notch (clearly visible at rest on both Pitch and Mod!)
    const float notchNorm = springReturn_ ? (0.50f - value_ * 0.34f) : (0.76f - value_ * 0.54f);
    const float ny = wheel.getY() + notchNorm * wheel.getHeight();
    const auto notch = juce::Rectangle<float>(wheel.getX() + 0.5f, ny - 5.5f, wheel.getWidth() - 1.0f, 11.0f);

    juce::ColourGradient notchGrad(juce::Colour(0xFF07090D), notch.getX(), notch.getY(),
                                   juce::Colour(0xFF535D70), notch.getX(), notch.getBottom(), false);
    notchGrad.addColour(0.50, juce::Colour(0xFF171C26));
    g.setGradientFill(notchGrad);
    g.fillRoundedRectangle(notch, 1.5f);

    g.setColour(juce::Colours::black.withAlpha(0.84f));
    g.drawHorizontalLine(int(notch.getY()), notch.getX(), notch.getRight());
    g.setColour(juce::Colours::white.withAlpha(0.32f));
    g.drawHorizontalLine(int(notch.getBottom()), notch.getX() + 1.0f, notch.getRight() - 1.0f);

    // Tight cylindrical shadow vignette where wheel tucks into chassis slot
    {
        juce::ColourGradient topV(juce::Colours::black.withAlpha(0.80f), 0.0f, wheel.getY(),
                                  juce::Colours::transparentBlack, 0.0f, wheel.getY() + 14.0f, false);
        g.setGradientFill(topV);
        g.fillRect(wheel.withHeight(14.0f));

        juce::ColourGradient botV(juce::Colours::transparentBlack, 0.0f, wheel.getBottom() - 13.0f,
                                  juce::Colours::black.withAlpha(0.78f), 0.0f, wheel.getBottom(), false);
        g.setGradientFill(botV);
        g.fillRect(wheel.withTop(wheel.getBottom() - 13.0f));
    }

    // Crisp white center detent ticks beside Pitch wheel slot
    if (springReturn_) {
        const float cy = wheel.getCentreY();
        g.setColour(juce::Colour(Palette::kSilkWhite).withAlpha(0.62f));
        g.drawLine(slotOuter.getX() - 5.0f, cy, slotOuter.getX() - 1.5f, cy, 1.25f);
        g.drawLine(slotOuter.getRight() + 1.5f, cy, slotOuter.getRight() + 5.0f, cy, 1.25f);
    }

    // Crisp authentic white silkscreen legend
    g.setColour(juce::Colour(Palette::kSilkWhite).withAlpha(0.92f));
    g.setFont(fontCondensed(10.0f));
    g.drawFittedText(name_, labelArea.toNearestInt(), juce::Justification::centred, 1);
}

void WheelControl::mouseDown(const juce::MouseEvent& e) {
    if (e.mods.isPopupMenu() || e.mods.isAltDown() || e.mods.isMiddleButtonDown()) {
        if ((e.mods.isPopupMenu() || e.mods.isAltDown()) && onRightClick)
            onRightClick();
        return;
    }
    dragging_ = true;
    dragStartVal_ = value_;
    dragStartY_   = float(e.y);
}

void WheelControl::mouseDrag(const juce::MouseEvent& e) {
    if (!dragging_) return;
    const float dy = dragStartY_ - float(e.y);
    const float rangePx = std::max(44.0f, float(getHeight()) * 0.62f);
    const float delta = dy / rangePx;
    setValue(springReturn_ ? (dragStartVal_ + delta * 2.0f) : (dragStartVal_ + delta), true);
}

void WheelControl::mouseUp(const juce::MouseEvent& e) {
    if (e.mods.isRightButtonDown() && !e.mods.isLeftButtonDown())
        return;
    releaseDrag();
}

void WheelControl::releaseDrag() {
    dragging_ = false;
    if (springReturn_) setValue(0.0f, true);
}

void WheelControl::mouseDoubleClick(const juce::MouseEvent& e) {
    if (e.mods.isPopupMenu() || e.mods.isAltDown() || e.mods.isMiddleButtonDown())
        return;
    if (onDoubleClickReset)
        onDoubleClickReset();
    const bool alreadyZero = std::fabs(value_) <= 1e-4f;
    setValue(0.0f, true);
    if (alreadyZero && onChange)
        onChange(0.0f);
}

void WheelControl::mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& wheel) {
    if (!scrollWheelEnabled_ || springReturn_ || std::fabs(wheel.deltaY) < 0.005f) return;
    setValue(value_ + wheel.deltaY * 0.25f, true);
}

// -----------------------------------------------------------------------------
// RibbonControl (Authentic Recessed Matte-Black Horizontal X/Z Ribbon Bar)
// -----------------------------------------------------------------------------

RibbonControl::RibbonControl() {
    setMouseCursor(juce::MouseCursor::CrosshairCursor);
    setTooltip("AN1x X / Z Capacitive Ribbon Controller (horizontal slide = X, vertical = Z pressure)");
}

RibbonControl::~RibbonControl() {
    if (touched_ && onTouch) {
        touched_ = false;
        onTouch(xPos_, 0.0f, false);
    }
}

void RibbonControl::setState(float x0to1, float z0to1, bool touched) {
    const float nx = std::clamp(x0to1, 0.0f, 1.0f);
    const float nz = std::clamp(z0to1, 0.0f, 1.0f);
    if (touched_ == touched && std::fabs(xPos_ - nx) < 0.002f && std::fabs(zPos_ - nz) < 0.002f)
        return;
    xPos_ = nx;
    zPos_ = nz;
    touched_ = touched;
    repaint();
}

juce::Rectangle<float> RibbonControl::getStripRect() const {
    return getLocalBounds().toFloat().withTrimmedBottom(15.0f).reduced(2.5f, 2.5f);
}

void RibbonControl::paint(juce::Graphics& g) {
    const auto b = getLocalBounds().toFloat();
    const auto labelArea = b.withTop(b.getBottom() - 14.0f);
    const auto outer = getStripRect();

    // Prominent molded beveled recess collar cut into the blue cheek deck (matching real AN1x)
    const auto collar = outer.expanded(2.4f);
    juce::ColourGradient bevel(juce::Colour(0xFF101D36), collar.getX(), collar.getY(),
                               juce::Colour(0xFF39568A), collar.getX(), collar.getBottom(), false);
    g.setGradientFill(bevel);
    g.fillRoundedRectangle(collar, 3.5f);
    g.setColour(juce::Colours::white.withAlpha(0.18f));
    g.drawHorizontalLine(int(collar.getBottom()), collar.getX() + 2.0f, collar.getRight() - 2.0f);

    // Matte-black recessed touch groove
    g.setColour(juce::Colour(0xFF05070B));
    g.fillRoundedRectangle(outer, 2.2f);

    const auto pad = outer.reduced(2.2f, 2.2f);
    juce::ColourGradient satin(juce::Colour(0xFF10141C), pad.getX(), pad.getY(),
                               juce::Colour(0xFF1A202B), pad.getX(), pad.getBottom(), false);
    g.setGradientFill(satin);
    g.fillRoundedRectangle(pad, 1.6f);

    // Subtle matte center reference groove (clean obsidian hardware surface)
    g.setColour(juce::Colours::white.withAlpha(0.11f));
    g.drawVerticalLine(int(pad.getCentreX()), pad.getY() + 3.0f, pad.getBottom() - 3.0f);

    if (touched_) {
        const float px = pad.getX() + xPos_ * pad.getWidth();
        const float glowW = 6.0f + zPos_ * 14.0f;
        g.setColour(juce::Colour(Palette::kBandTeal).withAlpha(0.30f + zPos_ * 0.36f));
        g.fillRoundedRectangle(px - glowW * 0.5f, pad.getY(), glowW, pad.getHeight(), 2.0f);
        g.setColour(juce::Colours::white);
        g.fillRoundedRectangle(px - 1.2f, pad.getY() + 1.0f, 2.4f, pad.getHeight() - 2.0f, 1.0f);
    }

    g.setColour(touched_ ? juce::Colour(Palette::kBandTeal) : juce::Colour(0xFF233044));
    g.drawRoundedRectangle(outer, 2.2f, 0.9f);

    g.setColour(juce::Colour(Palette::kSilkWhite).withAlpha(0.88f));
    g.setFont(fontCondensed(9.2f));
    g.drawFittedText("X / Z RIBBON", labelArea.toNearestInt(), juce::Justification::centred, 1);
}

void RibbonControl::updateFromMouse(const juce::MouseEvent& e) {
    const auto pad = getStripRect().reduced(2.5f, 2.5f);
    xPos_ = std::clamp((float(e.x) - pad.getX()) / std::max(1.0f, pad.getWidth()), 0.0f, 1.0f);
    zPos_ = std::clamp(1.0f - (float(e.y) - pad.getY()) / std::max(1.0f, pad.getHeight()), 0.15f, 1.0f);
    repaint();
    if (onTouch) onTouch(xPos_, zPos_, true);
}

void RibbonControl::mouseDown(const juce::MouseEvent& e) {
    if (e.mods.isPopupMenu() || e.mods.isAltDown() || e.mods.isMiddleButtonDown()) {
        if ((e.mods.isPopupMenu() || e.mods.isAltDown()) && onRightClick)
            onRightClick();
        return;
    }
    touched_ = true;
    updateFromMouse(e);
}

void RibbonControl::mouseDrag(const juce::MouseEvent& e) {
    if (touched_) updateFromMouse(e);
}

void RibbonControl::mouseUp(const juce::MouseEvent& e) {
    if (e.mods.isRightButtonDown() && !e.mods.isLeftButtonDown())
        return;
    releaseTouch();
}

void RibbonControl::releaseTouch() {
    if (!touched_) return;
    touched_ = false;
    zPos_ = 0.0f;
    repaint();
    if (onTouch) onTouch(xPos_, 0.0f, false);
}

} // namespace an1xui
