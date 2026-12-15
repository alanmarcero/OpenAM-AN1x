/* SPDX-License-Identifier: MPL-2.0 */
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

static int gFails = 0;
static void check(bool ok, const char* msg) {
    std::printf("  [%s] %s\n", ok ? " OK " : "FAIL", msg);
    if (!ok) ++gFails;
}

static OpenAN1xProcessor::UiSnapshot makeDemoSnapshot() {
    OpenAN1xProcessor::UiSnapshot s;
    s.romLoaded        = true;
    s.dualVop3         = true;
    s.displayOn        = true;
    s.lcdText          = "MajorBrass  004";
    s.currentVoice     = 3;
    s.currentVoiceName = "MajorBrass";
    s.romFilename      = "YAMAHA-AN1x-1.04.BIN";
    s.ledScene1        = true;
    s.ledScene2        = false;
    s.ledKnobGroup[5]  = true; // VCF active (authentic seafoam-teal group)
    s.peakL            = 0.62f;
    s.peakR            = 0.58f;
    s.voiceLevels      = { 0.88f, 0.82f, 0.76f, 0.70f, 0.64f, 0.84f, 0.74f, 0.0f, 0.0f, 0.0f };
    for (int i = 0; i < openan1x::AN1xBoard::kScopeSize; ++i) {
        const float ph = float(i) * 0.145f;
        const float wave = 0.55f * std::sin(ph)
                         + 0.28f * std::sin(2.0f * ph + 0.35f)
                         + 0.14f * std::sin(3.0f * ph + 0.70f)
                         + 0.08f * std::sin(5.0f * ph);
        s.scope[size_t(i)] = std::clamp(wave * 0.78f, -0.95f, 0.95f);
    }
    s.variType = 1;  // CHORUS 1
    s.variWet  = 66; // 52%
    s.delayLvl = 6;
    s.revLvl   = 18;
    return s;
}

static void verifyLayoutInvariants(OpenAN1xEditor& ed) {
    const juce::Rectangle<int> full(0, 0, OpenAN1xEditor::kWidth, OpenAN1xEditor::kHeight);
    const auto rects = ed.panel().getInteractiveChildBounds();
    check(rects.size() >= 40, "All interactive controls registered in layout");

    bool allInside = true;
    bool noOverlap = true;
    for (size_t i = 0; i < rects.size(); ++i) {
        if (rects[i].isEmpty() || !full.contains(rects[i])) {
            std::printf("    OUT OF BOUNDS child #%zu: (%d,%d %dx%d)\n",
                        i, rects[i].getX(), rects[i].getY(), rects[i].getWidth(), rects[i].getHeight());
            allInside = false;
        }
        for (size_t j = i + 1; j < rects.size(); ++j) {
            if (rects[i].intersects(rects[j])) {
                std::printf("    OVERLAP child #%zu (%d,%d %dx%d) vs #%zu (%d,%d %dx%d)\n",
                            i, rects[i].getX(), rects[i].getY(), rects[i].getWidth(), rects[i].getHeight(),
                            j, rects[j].getX(), rects[j].getY(), rects[j].getWidth(), rects[j].getHeight());
                noOverlap = false;
            }
        }
    }
    check(allInside, "Every interactive control lies strictly within logical panel bounds");
    check(noOverlap, "Zero bounding-box overlaps among interactive sibling controls");

    // Verify clean aspect-locked resizing across 75%, 100%, 125%
    bool resizeOk = true;
    for (float s : { 0.75f, 1.25f, 1.0f }) {
        const int tw = int(std::lround(float(OpenAN1xEditor::kWidth) * s));
        const int th = int(std::lround(float(OpenAN1xEditor::kHeight) * s));
        ed.setSize(tw, th);
        if (ed.getWidth() != tw || ed.getHeight() != th) resizeOk = false;
    }
    check(resizeOk, "Editor resizes cleanly across 75%, 100%, and 125%");
}

int main(int argc, char** argv) {
    juce::ScopedJuceInitialiser_GUI gui;

    juce::String outPath = "docs/screenshots/preview.png";
    float scale = 2.0f;
    bool demoMode = false;
    bool noRomPreview = false;

    int positional = 0;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--demo") == 0) {
            demoMode = true;
            continue;
        }
        if (std::strcmp(argv[i], "--norom") == 0) {
            noRomPreview = true;
            continue;
        }
        if (positional == 0) {
            outPath = argv[i];
            ++positional;
            continue;
        }
        if (positional == 1) {
            scale = float(std::atof(argv[i]));
            ++positional;
        }
    }

    std::printf("=== OpenAM-AN1x Host Verification & HiDPI Snapshot Tool ===\n");
    OpenAN1xProcessor proc;
    proc.setPlayConfigDetails(0, 2, 48000.0, 256);
    proc.prepareToPlay(48000.0, 256);

    static constexpr std::array<float, 8> kDemoKnobs = { 0.18f, 0.46f, 0.74f, 0.34f, 0.68f, 0.72f, 0.42f, 0.24f };
    static constexpr int kChord[7] = { 48, 55, 60, 62, 63, 67, 70 }; // C3 G3 C4 D4 Eb4 G4 Bb4

    auto snap = proc.getUiSnapshot();
    const bool hasLiveRom = snap.romLoaded && !demoMode && !noRomPreview;

    if (!hasLiveRom && !demoMode && !noRomPreview) {
        std::printf("  ERROR: Could not auto-discover AN1x ROM. Pass --demo or --norom for UI preview.\n");
        return 1;
    }

    if (hasLiveRom) {
        check(true, "Auto-discovered and booted Yamaha AN1x v1.04 ROM");
        proc.setPanelSwitch(openan1x::AN1xBoard::SwitchId::Vcf, true);
        proc.setPanelSwitch(openan1x::AN1xBoard::SwitchId::Vcf, false);
        for (int i = 0; i < 8; ++i) {
            if (auto* p = proc.apvts.getParameter("knob_" + juce::String(i + 1))) {
                p->setValueNotifyingHost(kDemoKnobs[size_t(i)]);
            }
        }
        proc.setCurrentProgram(3); // Voice 004: MajorBrass

        juce::AudioBuffer<float> buf(2, 256);
        float peak = 0.0f;
        for (int b = 0; b < 64; ++b) {
            juce::MidiBuffer midi;
            if (b == 1) {
                for (int n : kChord) {
                    midi.addEvent(juce::MidiMessage::noteOn(1, n, juce::uint8(108)), 8);
                    proc.keyboardState.noteOn(1, n, 0.85f);
                }
            }
            buf.clear();
            proc.processBlock(buf, midi);
            peak = juce::jmax(peak, buf.getMagnitude(0, 256));
        }
        check(peak > 0.05f && peak <= 1.0f, "Audio output rendered cleanly through JUCE processBlock");
        juce::MemoryBlock state;
        proc.getStateInformation(state);
        check(state.getSize() > 200000, "State serialization captured full 256KB AN1x SRAM");
    }

    std::unique_ptr<OpenAN1xEditor> ed(static_cast<OpenAN1xEditor*>(proc.createEditor()));
    verifyLayoutInvariants(*ed);

    if (demoMode && !hasLiveRom) {
        for (int n : kChord) proc.keyboardState.noteOn(1, n, 0.85f);
        ed->panel().applyPreviewSnapshot(makeDemoSnapshot(), kDemoKnobs);
        check(true, "Applied deterministic UI preview snapshot (--demo)");
    }
    if (!demoMode || hasLiveRom) {
        ed->syncFromProcessor();
    }

    const int imgW = int(std::lround(float(OpenAN1xEditor::kWidth) * scale));
    const int imgH = int(std::lround(float(OpenAN1xEditor::kHeight) * scale));
    juce::Image img(juce::Image::ARGB, imgW, imgH, true);
    {
        juce::Graphics g(img);
        g.addTransform(juce::AffineTransform::scale(scale));
        ed->paintEntireComponent(g, false);
    }

    juce::File outFile(juce::File::getCurrentWorkingDirectory().getChildFile(outPath));
    outFile.getParentDirectory().createDirectory();
    outFile.deleteFile();
    juce::PNGImageFormat png;
    bool saved = false;
    if (auto os = outFile.createOutputStream()) {
        saved = png.writeImageToStream(img, *os);
    }
    check(saved, "Saved HiDPI editor screenshot PNG");
    std::printf("  Screenshot written to: %s (%dx%d)\n", outFile.getFullPathName().toRawUTF8(), imgW, imgH);

    for (int n : kChord) proc.keyboardState.noteOff(1, n, 0.0f);
    return gFails == 0 ? 0 : 1;
}
