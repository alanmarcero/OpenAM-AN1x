/* SPDX-License-Identifier: MPL-2.0 */
#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <array>

namespace an1xui {

// Photorealistic 3D 61-key AN1x synthesizer keyboard (C1..C6, MIDI 36..96)
class An1xKeyboard : public juce::Component,
                     private juce::MidiKeyboardStateListener,
                     private juce::AsyncUpdater {
public:
    static constexpr int kLowestNote  = 36; // C1
    static constexpr int kHighestNote = 96; // C6 (61 keys: 36 white, 25 black)

    explicit An1xKeyboard(juce::MidiKeyboardState& state);
    ~An1xKeyboard() override;

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void releaseMouseNote();

private:
    juce::MidiKeyboardState& state_;
    int mouseDownNote_ = -1;
    int hoverNote_     = -1;

    static bool isBlackKey(int midiNote);
    juce::Rectangle<float> getKeyRect(int midiNote) const;
    int hitTestNote(juce::Point<float> p) const;
    float velocityFromY(float y, bool isBlack) const;

    void handleNoteOn(juce::MidiKeyboardState*, int midiChannel, int midiNoteNumber, float velocity) override;
    void handleNoteOff(juce::MidiKeyboardState*, int midiChannel, int midiNoteNumber, float velocity) override;
    void handleAsyncUpdate() override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(An1xKeyboard)
};

} // namespace an1xui
