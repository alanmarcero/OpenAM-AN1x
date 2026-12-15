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

void AN1xLcdView::drawDotChar(juce::Graphics& g, float x, float y, float cellW, float cellH, char ch) const {
    const float pxW  = cellW / 5.75f;
    const float pxH  = cellH / 8.35f;
    const float gapX = pxW * 0.16f;
    const float gapY = pxH * 0.16f;

    uint8_t rows[8] = {};
    unsigned char uc = static_cast<unsigned char>(ch);
    if (uc < 8) {
        for (int r = 0; r < 8; ++r) rows[r] = state_.cgram[uc][size_t(r)];
    } else if (uc >= 0x20 && uc <= 0x7E) {
        for (int r = 0; r < 7; ++r) rows[r] = kFont5x7[uc - 0x20][r];
    }

    for (int r = 0; r < 8; ++r) {
        for (int c = 0; c < 5; ++c) {
            bool on = ((rows[r] >> (4 - c)) & 1u) != 0;
            float dx = x + float(c) * (pxW + gapX);
            float dy = y + float(r) * (pxH + gapY);
            if (on) {
                // Authentic transreflective LCD depth shadow cast onto electroluminescent backing
                g.setColour(juce::Colour(Palette::kLcdPixelShad));
                g.fillRect(dx + 1.0f, dy + 1.15f, pxW, pxH);
                g.setColour(juce::Colour(Palette::kLcdPixelOn));
                g.fillRect(dx, dy, pxW, pxH);
            } else {
                g.setColour(juce::Colour(Palette::kLcdPixelOff));
                g.fillRect(dx, dy, pxW, pxH);
            }
        }
    }
}

void AN1xLcdView::drawScope(juce::Graphics& g, juce::Rectangle<float> r) const {
    g.setColour(juce::Colour(0xFF04070D));
    g.fillRoundedRectangle(r, 4.0f);
    g.setColour(juce::Colour(0xFF1D304D));
    g.drawRoundedRectangle(r, 4.0f, 0.85f);

    auto inner = r.reduced(5.0f, 4.0f);

    // Subtle oscilloscope graticule
    g.setColour(juce::Colour(Palette::kAccentCyan).withAlpha(0.09f));
    g.drawHorizontalLine(int(inner.getCentreY()), inner.getX(), inner.getRight());
    for (int i = 1; i < 4; ++i) {
        float vx = inner.getX() + (float(i) / 4.0f) * inner.getWidth();
        g.drawVerticalLine(int(vx), inner.getY(), inner.getBottom());
    }

    // Find rising zero-crossing near start for rock-steady waveform lock
    int trig = 0;
    constexpr int kDrawN = 200;
    for (int i = 1; i < kScopeSize - kDrawN - 1; ++i) {
        if (state_.scope[size_t(i - 1)] <= 0.0f && state_.scope[size_t(i)] > 0.0f) {
            trig = i;
            break;
        }
    }

    // Check peak so quiet signals stay readable without magnifying noise
    float peak = 0.0f;
    for (int i = 0; i < kDrawN; ++i) {
        peak = std::max(peak, std::fabs(state_.scope[size_t(trig + i)]));
    }
    float gain = (peak > 0.04f) ? std::min(1.65f, 0.85f / peak) : 1.0f;

    juce::Path wave;
    juce::Path fillArea;
    const float midY = inner.getCentreY();
    for (int i = 0; i < kDrawN; ++i) {
        float t = float(i) / float(kDrawN - 1);
        float px = inner.getX() + t * inner.getWidth();
        float s  = std::clamp(state_.scope[size_t(trig + i)] * gain, -1.0f, 1.0f);
        float py = midY - s * (inner.getHeight() * 0.43f);
        if (i == 0) {
            wave.startNewSubPath(px, py);
            fillArea.startNewSubPath(px, midY);
            fillArea.lineTo(px, py);
        } else {
            wave.lineTo(px, py);
            fillArea.lineTo(px, py);
        }
    }
    fillArea.lineTo(inner.getRight(), midY);
    fillArea.closeSubPath();

    // Phosphor area tint + bloom + crisp bright lime-cyan core trace
    juce::Colour traceCol = (peak > 0.01f) ? juce::Colour(Palette::kLcdGlowCtr) : juce::Colour(Palette::kAccentCyan).withAlpha(0.45f);
    if (peak > 0.01f) {
        juce::ColourGradient areaGrad(traceCol.withAlpha(0.16f), 0.0f, inner.getY(),
                                      traceCol.withAlpha(0.16f), 0.0f, inner.getBottom(), false);
        areaGrad.addColour(0.50, traceCol.withAlpha(0.02f));
        g.setGradientFill(areaGrad);
        g.fillPath(fillArea);

        g.setColour(traceCol.withAlpha(0.18f));
        g.strokePath(wave, juce::PathStrokeType(4.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour(traceCol.withAlpha(0.45f));
        g.strokePath(wave, juce::PathStrokeType(2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    g.setColour(traceCol);
    g.strokePath(wave, juce::PathStrokeType(1.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Tiny corner scope tag
    g.setColour(juce::Colour(Palette::kSilkMuted).withAlpha(0.48f));
    g.setFont(juce::FontOptions(7.4f, juce::Font::bold));
    g.drawText("VOP3 WAVE", r.reduced(5.0f, 2.5f).toNearestInt(), juce::Justification::topLeft);
}

void AN1xLcdView::drawTelemetry(juce::Graphics& g, juce::Rectangle<float> r) const {
    g.setColour(juce::Colour(0xFF04070D));
    g.fillRoundedRectangle(r, 4.0f);
    g.setColour(juce::Colour(0xFF1D304D));
    g.drawRoundedRectangle(r, 4.0f, 0.85f);

    auto inner = r.reduced(7.0f, 4.5f);

    // Top 2 rows: VOP3-1 (Voices 1-5) & VOP3-2 (Voices 6-10) LED jewels
    for (int chip = 0; chip < 2; ++chip) {
        float ry = inner.getY() + float(chip) * 13.0f;
        g.setColour(juce::Colour(Palette::kSilkMuted).withAlpha(0.85f));
        g.setFont(juce::FontOptions(7.8f, juce::Font::bold));
        g.drawText(chip == 0 ? "VOP3-1" : "VOP3-2", int(inner.getX()), int(ry), 42, 11, juce::Justification::centredLeft);

        juce::Colour c = (chip == 0) ? juce::Colour(Palette::kAccentCyan) : juce::Colour(Palette::kAccentAmber);
        for (int v = 0; v < 5; ++v) {
            float lvl = state_.voiceLevels[size_t(chip * 5 + v)];
            float lx = inner.getX() + 45.0f + float(v) * 19.5f;
            auto led = juce::Rectangle<float>(lx, ry + 2.0f, 14.5f, 6.8f);
            drawLedJewel(g, led, c, lvl > 0.04f, 0.45f + lvl * 0.55f);
        }
    }

    // Bottom 2 rows: 14-segment L / R Stereo Peak Meters
    const float peaks[2] = { state_.peakL, state_.peakR };
    const char* chLbl[2] = { "L", "R" };
    constexpr int kSegs = 14;
    const float mStartY = inner.getY() + 29.0f;
    for (int ch = 0; ch < 2; ++ch) {
        float ry = mStartY + float(ch) * 11.0f;
        g.setColour(juce::Colour(Palette::kSilkMuted).withAlpha(0.85f));
        g.setFont(juce::FontOptions(7.8f, juce::Font::bold));
        g.drawText(chLbl[ch], int(inner.getX()), int(ry - 1.0f), 11, 10, juce::Justification::centredLeft);

        float db = (peaks[ch] > 1e-4f) ? (20.0f * std::log10(peaks[ch])) : -60.0f;
        float norm = std::clamp((db + 42.0f) / 42.0f, 0.0f, 1.0f);
        int litCount = int(std::lround(norm * float(kSegs)));

        float segAreaW = inner.getWidth() - 15.0f;
        float pitch = segAreaW / float(kSegs);
        for (int s = 0; s < kSegs; ++s) {
            auto seg = juce::Rectangle<float>(inner.getX() + 14.0f + float(s) * pitch, ry + 1.0f, pitch - 2.0f, 7.0f);
            juce::Colour col = (s >= 12) ? juce::Colour(Palette::kLedRed)
                             : (s >= 9)  ? juce::Colour(Palette::kAccentAmber)
                                         : juce::Colour(Palette::kLedGreen);
            g.setColour(s < litCount ? col : col.withAlpha(0.14f));
            g.fillRoundedRectangle(seg, 1.2f);
        }
    }
}

void AN1xLcdView::paint(juce::Graphics& g) {
    auto outer = getLocalBounds().toFloat();

    // 1. Sculpted recessed outer chrome/cobalt lip around the smoked-acrylic visor
    g.setColour(juce::Colours::white.withAlpha(0.12f));
    g.fillRoundedRectangle(outer, 9.0f);

    // 2. Deep glossy smoked-acrylic visor body
    auto visor = outer.reduced(1.2f);
    juce::ColourGradient visorGrad(juce::Colour(0xFF141923), visor.getX(), visor.getY(),
                                   juce::Colour(0xFF06090F), visor.getX(), visor.getBottom(), false);
    g.setGradientFill(visorGrad);
    g.fillRoundedRectangle(visor, 8.0f);

    g.setColour(hovered_ ? juce::Colour(Palette::kAccentCyan).withAlpha(0.75f)
                         : juce::Colour(0xFF31496E));
    g.drawRoundedRectangle(visor, 8.0f, 1.1f);

    // Split visor: Upper backlit LCD window + Lower live scope & VOP3/meter strip
    auto content = visor.reduced(9.0f, 9.0f);
    auto lcdFrame = content.removeFromTop(114.0f);
    content.removeFromTop(8.0f);
    auto bottomStrip = content;

    // 3. Recessed dark gasket around the lime-green LCD
    g.setColour(juce::Colour(0xFF121A0E));
    g.fillRoundedRectangle(lcdFrame, 4.5f);
    auto screen = lcdFrame.reduced(2.5f, 2.5f);

    // Transreflective electroluminescent backlight gradient
    juce::ColourGradient bg(
        juce::Colour(state_.romLoaded ? Palette::kLcdGlowCtr : 0xFF7B9544),
        screen.getCentreX(), screen.getCentreY(),
        juce::Colour(state_.romLoaded ? Palette::kLcdGlowEdge : 0xFF5A6F2E),
        screen.getX(), screen.getY(), true);
    g.setGradientFill(bg);
    g.fillRoundedRectangle(screen, 3.0f);

    // Realistic recessed glass inner vignette shadow along top & left of LCD
    g.setColour(juce::Colours::black.withAlpha(0.28f));
    g.drawRoundedRectangle(screen, 3.0f, 1.8f);

    // Top LCD segmented status annunciators
    auto topBar = screen.reduced(8.0f, 5.0f).removeFromTop(14.0f);
    auto drawBadge = [&](juce::Rectangle<float> r, const juce::String& label, bool active) {
        g.setColour(juce::Colour(Palette::kLcdPixelOn).withAlpha(active ? 0.90f : 0.14f));
        if (active) {
            g.fillRoundedRectangle(r, 2.0f);
            g.setColour(juce::Colour(Palette::kLcdGlowCtr));
        } else {
            g.drawRoundedRectangle(r, 2.0f, 0.8f);
        }
        g.setFont(juce::FontOptions(8.4f, juce::Font::bold));
        g.drawFittedText(label, r.toNearestInt(), juce::Justification::centred, 1);
    };

    float bx = topBar.getX();
    drawBadge({ bx, topBar.getY(), 46.0f, 13.0f }, "SCENE 1", state_.scene1);   bx += 50.0f;
    drawBadge({ bx, topBar.getY(), 46.0f, 13.0f }, "SCENE 2", state_.scene2);   bx += 50.0f;
    drawBadge({ bx, topBar.getY(), 52.0f, 13.0f }, "10V DUAL", state_.dualVop3); bx += 56.0f;
    drawBadge({ bx, topBar.getY(), 38.0f, 13.0f }, "MDSP", state_.fxActive);

    g.setColour(juce::Colour(Palette::kLcdPixelOn).withAlpha(0.76f));
    g.setFont(juce::FontOptions(8.6f, juce::Font::bold));
    g.drawFittedText(hovered_ ? "128 VOICES >" : "VOICE PLAY",
                     topBar.withLeft(bx + 6.0f).toNearestInt(),
                     juce::Justification::centredRight, 1);

    g.setColour(juce::Colour(Palette::kLcdPixelOn).withAlpha(0.20f));
    g.drawHorizontalLine(int(topBar.getBottom() + 3.0f), screen.getX() + 7.0f, screen.getRight() - 7.0f);

    // Main 15-character HD44780 5x8 dot-matrix display with glass drop-shadow
    auto charArea = screen.reduced(9.0f, 5.0f).withTrimmedTop(21.0f).withTrimmedBottom(13.0f);
    juce::String line = state_.text.paddedRight(' ', 15).substring(0, 15);
    const float slotW  = charArea.getWidth() / 15.0f;
    const float cellW  = slotW * 0.85f;
    const float cellH  = std::min(charArea.getHeight(), cellW * 1.66f);
    const float startY = charArea.getCentreY() - cellH * 0.5f;

    for (int i = 0; i < 15; ++i) {
        float cx = charArea.getX() + float(i) * slotW + (slotW - cellW) * 0.5f;
        drawDotChar(g, cx, startY, cellW, cellH, char(line[i]));
    }

    // Bottom LCD status line
    auto botBar = screen.reduced(8.0f, 3.5f).removeFromBottom(12.0f);
    g.setColour(juce::Colour(Palette::kLcdPixelOn).withAlpha(0.72f));
    g.setFont(juce::FontOptions(8.6f, juce::Font::bold));
    juce::String footer = state_.toast.isNotEmpty()
        ? state_.toast
        : (state_.romLoaded ? juce::String("H8/3002 16MHz  |  2x YSS236 VOP3 @ 44.1kHz")
                            : juce::String("DROP AN1x 1.04 .BIN/.ZIP OR CLICK LOAD ROM"));
    g.drawFittedText(footer, botBar.toNearestInt(), juce::Justification::centredLeft, 1);

    // 4. Lower integrated dark glass strip: Live VOP3 Scope (left) + Voice/Peak Telemetry (right)
    auto scopeRect = bottomStrip.removeFromLeft(bottomStrip.getWidth() * 0.49f);
    bottomStrip.removeFromLeft(7.0f);
    drawScope(g, scopeRect);
    drawTelemetry(g, bottomStrip);

    // 5. Continuous subtle angled specular glass reflection across the entire smoked visor!
    {
        juce::Path sheen;
        sheen.addRoundedRectangle(visor.reduced(1.5f), 7.0f);
        g.saveState();
        g.reduceClipRegion(sheen);
        juce::ColourGradient refl(juce::Colours::white.withAlpha(0.085f), visor.getX(), visor.getY(),
                                  juce::Colours::transparentWhite, visor.getX() + visor.getWidth() * 0.25f,
                                  visor.getY() + visor.getHeight() * 0.55f, false);
        g.setGradientFill(refl);
        g.fillRect(visor.withHeight(visor.getHeight() * 0.55f));
        g.restoreState();
    }
}

void AN1xLcdView::mouseDown(const juce::MouseEvent&) {
    if (onClick) onClick();
}

} // namespace an1xui
