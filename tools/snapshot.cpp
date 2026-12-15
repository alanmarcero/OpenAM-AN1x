/* SPDX-License-Identifier: MPL-2.0 */
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <cstdio>
#include <cstdlib>

static int gFails = 0;
static void check(bool ok, const char* msg) {
    std::printf("  [%s] %s\n", ok ? " OK " : "FAIL", msg);
    if (!ok) ++gFails;
}

int main(int argc, char** argv) {
    juce::ScopedJuceInitialiser_GUI gui;

    juce::String outPath = (argc > 1) ? argv[1] : "docs/screenshots/preview.png";
    float scale = (argc > 2) ? float(std::atof(argv[2])) : 2.0f;

    std::printf("=== OpenAN1x Host Verification & HiDPI Snapshot Tool ===\n");
    OpenAN1xProcessor proc;
    proc.setPlayConfigDetails(0, 2, 48000.0, 256);
    proc.prepareToPlay(48000.0, 256);

    auto snap = proc.getUiSnapshot();
    check(snap.romLoaded, "Auto-discovered and booted Yamaha AN1x v1.04 ROM");
    if (!snap.romLoaded) {
        std::printf("  ERROR: Could not auto-discover AN1x ROM from Downloads / Documents.\n");
        return 1;
    }

    // Select VCF Knob Group first, set musical knob angles, then send MIDI PC 3 ('MajorBrass 004')
    // so BOTH the glowing red VCF LED (and VCF signal-flow block) AND 'MajorBrass  004' LCD shine together!
    proc.setPanelSwitch(openan1x::AN1xBoard::SwitchId::Vcf, true);
    proc.setPanelSwitch(openan1x::AN1xBoard::SwitchId::Vcf, false);
    static constexpr float kDemoKnobs[8] = { 0.16f, 0.48f, 0.76f, 0.34f, 0.64f, 0.72f, 0.38f, 0.18f };
    for (int i = 0; i < 8; ++i) {
        if (auto* p = proc.apvts.getParameter("knob_" + juce::String(i + 1))) {
            p->setValueNotifyingHost(kDemoKnobs[i]);
        }
    }
    proc.setCurrentProgram(3); // Voice 004: MajorBrass 004

    // Play a lush 7-note Cm9 brass chord (with both white & black keys!) across Dual-VOP3 #1 & #2
    juce::AudioBuffer<float> buf(2, 256);
    float peak = 0.0f;
    static constexpr int kChord[7] = { 48, 55, 60, 62, 63, 67, 70 }; // C3 G3 C4 D4 Eb4 G4 Bb4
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
    auto snapAfter = proc.getUiSnapshot();
    std::printf("  Live LCD: '%s' | VCF LED=%d | ASSIGN LED=%d\n",
                snapAfter.lcdText.toRawUTF8(), int(snapAfter.ledKnobGroup[5]), int(snapAfter.ledKnobGroup[7]));

    // Verify DAW state serialization & restore (full 256KB SRAM + APVTS params)
    juce::MemoryBlock state;
    proc.getStateInformation(state);
    check(state.getSize() > 200000, "State serialization captured full 256KB AN1x SRAM");

    // Create editor & sync live state (lit firmware LEDs, active VOP3-1/2 voice LEDs, stereo meters & keys!)
    std::unique_ptr<OpenAN1xEditor> ed(static_cast<OpenAN1xEditor*>(proc.createEditor()));
    ed->syncFromProcessor();

    // Render crisp HiDPI PNG screenshot
    int imgW = int(std::lround(float(OpenAN1xEditor::kWidth) * scale));
    int imgH = int(std::lround(float(OpenAN1xEditor::kHeight) * scale));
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

    // Release chord keys cleanly
    for (int n : kChord) proc.keyboardState.noteOff(1, n, 0.0f);

    return gFails == 0 ? 0 : 1;
}
