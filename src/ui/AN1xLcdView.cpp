/* SPDX-License-Identifier: MPL-2.0 */
#include "AN1xLcdView.h"
#include "AN1xLook.h"
#include <algorithm>
#include <cmath>

namespace an1xui {

namespace {
static const uint8_t kFont5x7[95][7] = {
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00}, {0x04,0x04,0x04,0x04,0x00,0x00,0x04},
    {0x0A,0x0A,0x0A,0x00,0x00,0x00,0x00}, {0x0A,0x0A,0x1F,0x0A,0x1F,0x0A,0x0A},
    {0x04,0x0F,0x14,0x0E,0x05,0x1E,0x04}, {0x18,0x19,0x02,0x04,0x08,0x13,0x03},
    {0x0C,0x12,0x14,0x08,0x15,0x12,0x0D}, {0x06,0x04,0x08,0x00,0x00,0x00,0x00},
    {0x02,0x04,0x08,0x08,0x08,0x04,0x02}, {0x08,0x04,0x02,0x02,0x02,0x04,0x08},
    {0x00,0x04,0x15,0x0E,0x15,0x04,0x00}, {0x00,0x04,0x04,0x1F,0x04,0x04,0x00},
    {0x00,0x00,0x00,0x00,0x06,0x04,0x08}, {0x00,0x00,0x00,0x1F,0x00,0x00,0x00},
    {0x00,0x00,0x00,0x00,0x00,0x06,0x06}, {0x00,0x01,0x02,0x04,0x08,0x10,0x00},
    {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E},
    {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}, {0x1F,0x02,0x04,0x02,0x01,0x11,0x0E},
    {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E},
    {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}, {0x1F,0x01,0x02,0x04,0x08,0x08,0x08},
    {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}, {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C},
    {0x00,0x06,0x06,0x00,0x06,0x06,0x00}, {0x00,0x06,0x06,0x00,0x06,0x04,0x08},
    {0x02,0x04,0x08,0x10,0x08,0x04,0x02}, {0x00,0x00,0x1F,0x00,0x1F,0x00,0x00},
    {0x08,0x04,0x02,0x01,0x02,0x04,0x08}, {0x0E,0x11,0x01,0x02,0x04,0x00,0x04},
    {0x0E,0x11,0x01,0x0D,0x15,0x15,0x0E}, {0x0E,0x11,0x11,0x11,0x1F,0x11,0x11},
    {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}, {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E},
    {0x1C,0x12,0x11,0x11,0x11,0x12,0x1C}, {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F},
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}, {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F},
    {0x11,0x11,0x11,0x1F,0x11,0x11,0x11}, {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E},
    {0x07,0x02,0x02,0x02,0x02,0x12,0x0C}, {0x11,0x12,0x14,0x18,0x14,0x12,0x11},
    {0x10,0x10,0x10,0x10,0x10,0x10,0x1F}, {0x11,0x1B,0x15,0x15,0x11,0x11,0x11},
    {0x11,0x11,0x19,0x15,0x13,0x11,0x11}, {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E},
    {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}, {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D},
    {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}, {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E},
    {0x1F,0x04,0x04,0x04,0x04,0x04,0x04}, {0x11,0x11,0x11,0x11,0x11,0x11,0x0E},
    {0x11,0x11,0x11,0x11,0x11,0x0A,0x04}, {0x11,0x11,0x11,0x15,0x15,0x15,0x0A},
    {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}, {0x11,0x11,0x11,0x0A,0x04,0x04,0x04},
    {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}, {0x0E,0x08,0x08,0x08,0x08,0x08,0x0E},
    {0x00,0x10,0x08,0x04,0x02,0x01,0x00}, {0x0E,0x02,0x02,0x02,0x02,0x02,0x0E},
    {0x04,0x0A,0x11,0x00,0x00,0x00,0x00}, {0x00,0x00,0x00,0x00,0x00,0x00,0x1F},
    {0x08,0x04,0x02,0x00,0x00,0x00,0x00}, {0x00,0x00,0x0E,0x01,0x0F,0x11,0x0F},
    {0x10,0x10,0x16,0x19,0x11,0x11,0x1E}, {0x00,0x00,0x0E,0x10,0x10,0x11,0x0E},
    {0x01,0x01,0x0D,0x13,0x11,0x11,0x0F}, {0x00,0x00,0x0E,0x11,0x1F,0x10,0x0E},
    {0x06,0x09,0x08,0x1C,0x08,0x08,0x08}, {0x00,0x00,0x0F,0x11,0x0F,0x01,0x0E},
    {0x10,0x10,0x16,0x19,0x11,0x11,0x11}, {0x04,0x00,0x0C,0x04,0x04,0x04,0x0E},
    {0x02,0x00,0x06,0x02,0x02,0x12,0x0C}, {0x10,0x10,0x12,0x14,0x18,0x14,0x12},
    {0x0C,0x04,0x04,0x04,0x04,0x04,0x0E}, {0x00,0x00,0x1A,0x15,0x15,0x11,0x11},
    {0x00,0x00,0x16,0x19,0x11,0x11,0x11}, {0x00,0x00,0x0E,0x11,0x11,0x11,0x0E},
    {0x00,0x00,0x1E,0x11,0x1E,0x10,0x10}, {0x00,0x00,0x0D,0x13,0x0F,0x01,0x01},
    {0x00,0x00,0x16,0x19,0x10,0x10,0x10}, {0x00,0x00,0x0E,0x10,0x0E,0x01,0x1E},
    {0x08,0x08,0x1C,0x08,0x08,0x09,0x06}, {0x00,0x00,0x11,0x11,0x11,0x13,0x0D},
    {0x00,0x00,0x11,0x11,0x11,0x0A,0x04}, {0x00,0x00,0x11,0x11,0x15,0x15,0x0A},
    {0x00,0x00,0x11,0x0A,0x04,0x0A,0x11}, {0x00,0x00,0x11,0x11,0x0F,0x01,0x0E},
    {0x00,0x00,0x1F,0x02,0x04,0x08,0x1F}, {0x02,0x04,0x04,0x08,0x04,0x04,0x02},
    {0x04,0x04,0x04,0x04,0x04,0x04,0x04}, {0x08,0x04,0x04,0x02,0x04,0x04,0x08},
    {0x00,0x08,0x15,0x02,0x00,0x00,0x00},
};
} // namespace

bool AN1xLcdView::State::operator==(const State& o) const {
    return text == o.text && cgram == o.cgram && displayOn == o.displayOn &&
           romLoaded == o.romLoaded && scene1 == o.scene1 && scene2 == o.scene2 &&
           dualVop3 == o.dualVop3 && fxActive == o.fxActive && voiceNum == o.voiceNum &&
           std::fabs(activeKnobNorm - o.activeKnobNorm) < 1e-4f && toast == o.toast;
}

AN1xLcdView::AN1xLcdView() {
    setMouseCursor(juce::MouseCursor::PointingHandCursor);
}

void AN1xLcdView::setState(const State& s) {
    if (state_ == s) return;
    state_ = s;
    repaint();
}

std::pair<juce::String, juce::String> AN1xLcdView::splitLcdRows(const juce::String& ddram15) {
    // Preserve exact physical 10+5 DDRAM character column alignment (never strip leading spaces)
    const juce::String raw = ddram15.paddedRight(' ', 15).substring(0, 15);
    return { raw.substring(0, 10), raw.substring(10, 15) };
}

const char* AN1xLcdView::getVariationFxName(uint8_t variType) {
    static constexpr const char* kNames[15] = {
        "THRU", "CHORUS 1", "CHORUS 2", "FLANGER", "SYMPHONIC",
        "PHASER", "AUTO PAN", "ROTARY", "PITCH CHG", "EXCITER",
        "COMP", "AUTO WAH", "DISTORT", "OVERDRV", "AMP SIM"
    };
    return kNames[std::min<int>(variType, 14)];
}

void AN1xLcdView::drawDotChar(juce::Graphics& g, float x, float y, float cellW, float cellH, char ch) const {
    const float pxW  = cellW / 5.72f;
    const float pxH  = cellH / 8.20f;
    const float gapX = pxW * 0.16f;
    const float gapY = pxH * 0.16f;

    uint8_t rows[8] = {};
    const unsigned char uc = static_cast<unsigned char>(ch);
    if (uc < 0x10) {
        for (int r = 0; r < 8; ++r) rows[r] = state_.cgram[uc & 7u][size_t(r)];
    }
    if (uc >= 0x20 && uc <= 0x7E) {
        for (int r = 0; r < 7; ++r) rows[r] = kFont5x7[uc - 0x20][r];
    }

    for (int r = 0; r < 8; ++r) {
        for (int c = 0; c < 5; ++c) {
            const bool on = ((rows[r] >> (4 - c)) & 1u) != 0;
            const float dx = x + float(c) * (pxW + gapX);
            const float dy = y + float(r) * (pxH + gapY);
            if (!on) {
                g.setColour(juce::Colour(Palette::kLcdGhost));
                g.fillRect(dx, dy, pxW, pxH);
                continue;
            }
            g.setColour(juce::Colour(Palette::kLcdShadow));
            g.fillRect(dx + 0.9f, dy + 1.0f, pxW, pxH);
            g.setColour(juce::Colour(Palette::kLcdInk));
            g.fillRect(dx, dy, pxW, pxH);
        }
    }
}

void AN1xLcdView::drawLcdGlass(juce::Graphics& g, juce::Rectangle<float> frame) const {
    // Recessed dark bezel gasket around LCD glass
    g.setColour(juce::Colour(0xFF06080B));
    g.fillRoundedRectangle(frame, 4.0f);
    g.setColour(hovered_ ? juce::Colour(Palette::kBandTeal).withAlpha(0.75f)
                         : juce::Colour(0xFF2B3442));
    g.drawRoundedRectangle(frame, 4.0f, 1.0f);

    const auto screen = frame.reduced(3.0f, 3.0f);

    // Authentic warm backlit sage-green AN1x glass
    const juce::Colour ctrCol  = juce::Colour(state_.romLoaded ? Palette::kLcdCtr : Palette::kLcdStandbyCtr);
    const juce::Colour edgeCol = juce::Colour(state_.romLoaded ? Palette::kLcdEdge : Palette::kLcdStandbyEdge);
    juce::ColourGradient backlight(ctrCol, screen.getCentreX(), screen.getCentreY(),
                                   edgeCol, screen.getX(), screen.getY(), true);
    g.setGradientFill(backlight);
    g.fillRoundedRectangle(screen, 2.5f);

    // Recessed inner bevel shadow along top and left edge of glass
    g.setColour(juce::Colours::black.withAlpha(0.28f));
    g.drawRoundedRectangle(screen, 2.5f, 1.6f);
    juce::ColourGradient topEdgeSh(juce::Colours::black.withAlpha(0.20f), 0.0f, screen.getY(),
                                   juce::Colours::transparentBlack, 0.0f, screen.getY() + 10.0f, false);
    g.setGradientFill(topEdgeSh);
    g.fillRect(screen.withHeight(10.0f));

    // Split authentic 15-char AN1x DDRAM string into exact physical Row 1 (0..9) + Row 2 (10..14)
    const auto [row1, row2] = splitLcdRows(state_.text);

    const auto inner = screen.reduced(8.0f, 5.5f);

    // Top tiny segmented LCD header strip
    const auto topStatus = inner.withHeight(12.0f);
    g.setColour(juce::Colour(Palette::kLcdInk).withAlpha(state_.romLoaded ? 0.72f : 0.45f));
    g.setFont(fontCondensed(8.2f));
    g.drawText(state_.romLoaded ? "VOICE" : "STANDBY", topStatus.toNearestInt(), juce::Justification::centredLeft);
    g.drawText(hovered_ ? (state_.romLoaded ? "BROWSE 128 >" : "LOAD ROM >")
                        : (state_.romLoaded ? "PLAY MODE" : "NO ROM"),
               topStatus.toNearestInt(), juce::Justification::centredRight);

    g.setColour(juce::Colour(Palette::kLcdInk).withAlpha(0.16f));
    g.drawHorizontalLine(int(topStatus.getBottom() + 2.0f), inner.getX(), inner.getRight());

    // Compact, authentic landscape layout (zero empty vertical desert between Row 2 and DATA bar)
    const auto row1Area = inner.withTrimmedTop(16.0f).withHeight(37.0f);
    const float slotW1 = row1Area.getWidth() / 10.0f;
    const float cellW1 = slotW1 * 0.85f;
    const float cellH1 = std::min(row1Area.getHeight(), cellW1 * 1.72f);
    const float row1Y  = row1Area.getCentreY() - cellH1 * 0.5f;
    for (int i = 0; i < 10; ++i) {
        const float cx = row1Area.getX() + float(i) * slotW1 + (slotW1 - cellW1) * 0.5f;
        drawDotChar(g, cx, row1Y, cellW1, cellH1, char(row1[i]));
    }

    // Row 2 Left: exact 5 dot-matrix DDRAM columns + Row 2 Right: authentic segmented AN1x icons
    const auto row2Area = inner.withTrimmedTop(56.0f).withHeight(38.0f);
    const float leftW = row2Area.getWidth() * 0.50f;
    const float slotW2 = leftW / 5.0f;
    const float cellW2 = slotW2 * 0.85f;
    const float cellH2 = std::min(row2Area.getHeight(), cellW2 * 1.70f);
    const float row2Y  = row2Area.getCentreY() - cellH2 * 0.5f;
    for (int i = 0; i < 5; ++i) {
        const float cx = row2Area.getX() + float(i) * slotW2 + (slotW2 - cellW2) * 0.5f;
        drawDotChar(g, cx, row2Y, cellW2, cellH2, char(row2[i]));
    }

    // Authentic AN1x segmented right-side LCD icons
    auto iconCol = row2Area.withTrimmedLeft(leftW + 4.0f);
    auto drawLcdPill = [&](juce::Rectangle<float> r, const juce::String& lbl, bool active) {
        g.setFont(fontCondensed(8.2f));
        if (active) {
            g.setColour(juce::Colour(Palette::kLcdInk).withAlpha(0.88f));
            g.fillRoundedRectangle(r, 1.8f);
            g.setColour(ctrCol);
            g.drawFittedText(lbl, r.toNearestInt(), juce::Justification::centred, 1);
            return;
        }
        g.setColour(juce::Colour(Palette::kLcdInk).withAlpha(0.18f));
        g.drawRoundedRectangle(r, 1.8f, 0.7f);
        g.drawFittedText(lbl, r.toNearestInt(), juce::Justification::centred, 1);
    };

    const float pillW = (iconCol.getWidth() - 4.0f) * 0.5f;
    const float pillH = 14.0f;
    drawLcdPill({ iconCol.getX(), iconCol.getY() + 3.0f, pillW, pillH }, "SCENE 1", state_.romLoaded && state_.scene1);
    drawLcdPill({ iconCol.getX() + pillW + 4.0f, iconCol.getY() + 3.0f, pillW, pillH }, "SCENE 2", state_.romLoaded && state_.scene2);
    drawLcdPill({ iconCol.getX(), iconCol.getY() + 20.0f, pillW, pillH }, "10V DUAL", state_.romLoaded && state_.dualVop3);
    drawLcdPill({ iconCol.getX() + pillW + 4.0f, iconCol.getY() + 20.0f, pillW, pillH },
                state_.fxActive ? "MDSP" : "EF BYP", state_.romLoaded);

    // Subtle hairline separator above bottom Knob Data Graph / Toast row
    const float sepY = inner.getBottom() - 25.0f;
    g.setColour(juce::Colour(Palette::kLcdInk).withAlpha(0.18f));
    g.drawHorizontalLine(int(sepY), inner.getX(), inner.getRight());

    const auto botArea = inner.withTop(sepY + 3.0f);
    if (state_.toast.isNotEmpty()) {
        g.setColour(juce::Colour(Palette::kLcdInk).withAlpha(0.88f));
        g.setFont(fontCondensed(9.6f));
        g.drawFittedText(state_.toast, botArea.toNearestInt(), juce::Justification::centredLeft, 1);
    }
    if (state_.toast.isEmpty()) {
        // Authentic AN1x 11-segment Knob Data Graph
        g.setColour(juce::Colour(Palette::kLcdInk).withAlpha(state_.romLoaded ? 0.80f : 0.42f));
        g.setFont(fontCondensed(8.8f));
        g.drawText("DATA", int(botArea.getX()), int(botArea.getY()), 28, int(botArea.getHeight()),
                   juce::Justification::centredLeft);

        constexpr int kBars = 11;
        const int activeBar = std::clamp(int(std::lround(state_.activeKnobNorm * float(kBars - 1))), 0, kBars - 1);
        const float graphX = botArea.getX() + 33.0f;
        const float barAreaW = std::max(72.0f, botArea.getWidth() - 62.0f);
        const float barPitch = barAreaW / float(kBars);
        const float barW = std::max(4.5f, barPitch - 2.6f);
        for (int b = 0; b < kBars; ++b) {
            const float bh = (b == 5) ? (botArea.getHeight() - 2.0f) : (botArea.getHeight() - 5.5f);
            const float by = botArea.getBottom() - bh - 1.0f;
            const bool lit = state_.romLoaded && (b <= activeBar);
            g.setColour(juce::Colour(Palette::kLcdInk).withAlpha(lit ? 0.88f : 0.16f));
            g.fillRect(graphX + float(b) * barPitch, by, barW, bh);
        }

        const int pct = int(std::lround(state_.activeKnobNorm * 127.0f));
        g.setColour(juce::Colour(Palette::kLcdInk).withAlpha(state_.romLoaded ? 0.82f : 0.40f));
        g.setFont(fontCondensed(9.2f));
        g.drawText(state_.romLoaded ? juce::String(pct) : "---",
                   botArea.withTrimmedLeft(botArea.getWidth() - 26.0f).toNearestInt(),
                   juce::Justification::centredRight);
    }

    // Subtle diagonal specular reflection across LCD glass
    {
        juce::Path clip;
        clip.addRoundedRectangle(screen, 2.5f);
        g.saveState();
        g.reduceClipRegion(clip);
        juce::ColourGradient sheen(juce::Colours::white.withAlpha(0.12f), screen.getX(), screen.getY(),
                                   juce::Colours::transparentWhite, screen.getX() + screen.getWidth() * 0.45f,
                                   screen.getY() + screen.getHeight() * 0.65f, false);
        g.setGradientFill(sheen);
        g.fillRect(screen);
        g.restoreState();
    }
}

void AN1xLcdView::paint(juce::Graphics& g) {
    drawLcdGlass(g, getLocalBounds().toFloat());
}

void AN1xLcdView::mouseDown(const juce::MouseEvent& e) {
    if (e.mods.isPopupMenu() || e.mods.isAltDown() || e.mods.isMiddleButtonDown())
        return;
    if (onClick) onClick();
}

} // namespace an1xui
