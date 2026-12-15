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

AN1xLcdView::AN1xLcdView() {
    setMouseCursor(juce::MouseCursor::PointingHandCursor);
}

void AN1xLcdView::setState(const State& s) {
    state_ = s;
    repaint();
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
    if (uc < 8) {
        for (int r = 0; r < 8; ++r) rows[r] = state_.cgram[uc][size_t(r)];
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

    // Authentic warm backlit sage-green Yamaha AN1x glass
    const juce::Colour ctrCol  = juce::Colour(state_.romLoaded ? 0xFFB8CFA2 : 0xFF778A6E);
    const juce::Colour edgeCol = juce::Colour(state_.romLoaded ? 0xFF8AA379 : 0xFF5A6C53);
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

    // Split authentic 15-char AN1x DDRAM string into physical Row 1 (chars 0..9) + Row 2 (chars 10..14)
    const juce::String raw = state_.text.paddedRight(' ', 15).substring(0, 15);
    const juce::String row1 = raw.substring(0, 10);
    const juce::String row2 = raw.substring(10, 15).trimStart().paddedRight(' ', 5).substring(0, 5);

    const auto inner = screen.reduced(8.0f, 6.0f);

    // Top tiny segmented LCD header strip
    const auto topStatus = inner.withHeight(12.0f);
    g.setColour(juce::Colour(Palette::kLcdInk).withAlpha(state_.romLoaded ? 0.72f : 0.45f));
    g.setFont(fontCondensed(8.2f));
    g.drawText(state_.romLoaded ? "VOICE" : "STANDBY", topStatus.toNearestInt(), juce::Justification::centredLeft);
    g.drawText(hovered_ ? "BROWSE 128 >" : (state_.romLoaded ? "PLAY MODE" : "NO ROM"),
               topStatus.toNearestInt(), juce::Justification::centredRight);

    g.setColour(juce::Colour(Palette::kLcdInk).withAlpha(0.16f));
    g.drawHorizontalLine(int(topStatus.getBottom() + 2.0f), inner.getX(), inner.getRight());

    // Row 1: 10 big crisp 5x7 dot-matrix characters (e.g. "MajorBrass")
    const auto row1Area = inner.withTrimmedTop(18.0f).withHeight(40.0f);
    const float slotW1 = row1Area.getWidth() / 10.0f;
    const float cellW1 = slotW1 * 0.85f;
    const float cellH1 = std::min(row1Area.getHeight(), cellW1 * 1.74f);
    const float row1Y  = row1Area.getCentreY() - cellH1 * 0.5f;
    for (int i = 0; i < 10; ++i) {
        const float cx = row1Area.getX() + float(i) * slotW1 + (slotW1 - cellW1) * 0.5f;
        drawDotChar(g, cx, row1Y, cellW1, cellH1, char(row1[i]));
    }

    // Row 2 Left: 5 big dot-matrix characters (e.g. "004  ") + Row 2 Right: authentic LCD icons
    const auto row2Area = inner.withTrimmedTop(64.0f).withHeight(38.0f);
    const float leftW = row2Area.getWidth() * 0.50f;
    const float slotW2 = leftW / 5.0f;
    const float cellW2 = slotW2 * 0.85f;
    const float cellH2 = std::min(row2Area.getHeight(), cellW2 * 1.72f);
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
    drawLcdPill({ iconCol.getX(), iconCol.getY() + 2.0f, pillW, pillH }, "SCENE 1", state_.romLoaded && state_.scene1);
    drawLcdPill({ iconCol.getX() + pillW + 4.0f, iconCol.getY() + 2.0f, pillW, pillH }, "SCENE 2", state_.romLoaded && state_.scene2);
    drawLcdPill({ iconCol.getX(), iconCol.getY() + 20.0f, pillW, pillH }, "10V DUAL", state_.romLoaded && state_.dualVop3);
    drawLcdPill({ iconCol.getX() + pillW + 4.0f, iconCol.getY() + 20.0f, pillW, pillH },
                state_.fxActive ? "MDSP" : "EF BYP", state_.romLoaded);

    // Subtle hairline separator above bottom Knob Data Graph / Toast row
    const float sepY = inner.getBottom() - 28.0f;
    g.setColour(juce::Colour(Palette::kLcdInk).withAlpha(0.18f));
    g.drawHorizontalLine(int(sepY), inner.getX(), inner.getRight());

    const auto botArea = inner.withTop(sepY + 4.0f);
    if (state_.toast.isNotEmpty()) {
        g.setColour(juce::Colour(Palette::kLcdInk).withAlpha(0.88f));
        g.setFont(fontCondensed(9.6f));
        g.drawFittedText(state_.toast, botArea.toNearestInt(), juce::Justification::centredLeft, 1);
    }
    if (state_.toast.isEmpty()) {
        // Authentic Yamaha AN1x 11-segment Knob Data Graph
        g.setColour(juce::Colour(Palette::kLcdInk).withAlpha(state_.romLoaded ? 0.80f : 0.42f));
        g.setFont(fontCondensed(8.8f));
        g.drawText("DATA", int(botArea.getX()), int(botArea.getY()), 30, int(botArea.getHeight()),
                   juce::Justification::centredLeft);

        constexpr int kBars = 11;
        const int activeBar = std::clamp(int(std::lround(state_.activeKnobNorm * float(kBars - 1))), 0, kBars - 1);
        const float graphX = botArea.getX() + 34.0f;
        const float barPitch = 8.4f;
        for (int b = 0; b < kBars; ++b) {
            const float bh = (b == 5) ? (botArea.getHeight() - 2.5f) : (botArea.getHeight() - 6.0f);
            const float by = botArea.getBottom() - bh - 1.5f;
            const bool lit = state_.romLoaded && (b <= activeBar);
            g.setColour(juce::Colour(Palette::kLcdInk).withAlpha(lit ? 0.88f : 0.16f));
            g.fillRect(graphX + float(b) * barPitch, by, 5.8f, bh);
        }

        const int pct = int(std::lround(state_.activeKnobNorm * 127.0f));
        g.setColour(juce::Colour(Palette::kLcdInk).withAlpha(state_.romLoaded ? 0.82f : 0.40f));
        g.setFont(fontCondensed(9.2f));
        g.drawText(state_.romLoaded ? juce::String(pct) : "---",
                   botArea.withTrimmedLeft(126.0f).toNearestInt(),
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

void AN1xLcdView::drawMdspStrip(juce::Graphics& g, juce::Rectangle<float> strip) const {
    g.setColour(juce::Colour(Palette::kGlassDark));
    g.fillRoundedRectangle(strip, 3.0f);
    g.setColour(juce::Colour(0xFF263141));
    g.drawRoundedRectangle(strip, 3.0f, 0.9f);

    const auto inner = strip.reduced(7.0f, 3.5f);
    const auto topRow = inner.withHeight(inner.getHeight() * 0.50f);
    const auto botRow = inner.withTop(topRow.getBottom());

    // Top row: live Variation FX type & wet percent + green active LED
    const bool fxLive = state_.romLoaded && state_.fxActive;
    drawRoundLed(g, topRow.getX() + 3.5f, topRow.getCentreY(), 2.6f,
                 juce::Colour(Palette::kLedGreen), fxLive, 0.95f);

    const int wetPct = int(std::lround(float(state_.variWet) * 100.0f / 127.0f));
    const juce::String variText = !state_.romLoaded
        ? juce::String("MDSP STANDBY")
        : (state_.fxActive
            ? (juce::String(getVariationFxName(state_.variType)) + " " + juce::String(wetPct) + "%")
            : juce::String("MDSP BYPASS"));
    g.setColour(fxLive ? juce::Colour(Palette::kLcdCtr) : juce::Colour(Palette::kSilkMuted));
    g.setFont(fontSemiCondensed(10.0f));
    g.drawFittedText(variText, topRow.withTrimmedLeft(11.0f).toNearestInt(), juce::Justification::centredLeft, 1);

    g.setColour(juce::Colour(Palette::kSilkMuted).withAlpha(0.75f));
    g.setFont(fontCondensed(8.5f));
    g.drawFittedText("YSS233", topRow.toNearestInt(), juce::Justification::centredRight, 1);

    // Bottom row: Delay & Reverb send levels
    const juce::String sendText = "DLY " + juce::String(int(state_.delayLvl))
                                + "   |   REV " + juce::String(int(state_.revLvl));
    g.setColour(juce::Colour(Palette::kSilkWhite).withAlpha(0.84f));
    g.setFont(fontCondensed(9.5f));
    g.drawFittedText(sendText, botRow.toNearestInt(), juce::Justification::centredLeft, 1);

    g.setColour(juce::Colour(Palette::kBandTeal).withAlpha(0.82f));
    g.setFont(fontCondensed(8.5f));
    g.drawFittedText("44.1 kHz", botRow.toNearestInt(), juce::Justification::centredRight, 1);
}

void AN1xLcdView::paint(juce::Graphics& g) {
    auto b = getLocalBounds().toFloat();
    auto fxStrip = b.removeFromBottom(38.0f);
    b.removeFromBottom(8.0f);
    drawLcdGlass(g, b);
    drawMdspStrip(g, fxStrip);
}

void AN1xLcdView::mouseDown(const juce::MouseEvent&) {
    if (onClick) onClick();
}

} // namespace an1xui
