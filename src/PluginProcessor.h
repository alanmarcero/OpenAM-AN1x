/* SPDX-License-Identifier: MPL-2.0 */
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include "hw/AN1xBoard.h"

#include <array>
#include <atomic>
#include <mutex>
#include <vector>

class OpenAN1xProcessor : public juce::AudioProcessor {
public:
    struct UiSnapshot {
        juce::String lcdText = "NO ROM LOADED  ";
        std::array<std::array<uint8_t, 8>, 8> cgram{};
        bool displayOn = false;
        bool romLoaded = false;
        bool dualVop3  = true;

        int currentVoice = 0;
        juce::String currentVoiceName;
        juce::String romFilename;
        juce::String statusToast;

        // Live firmware LED states (decoded from 0x23C945..0x23C94C)
        bool ledScene1 = true;
        bool ledScene2 = false;
        std::array<bool, 8> ledKnobGroup{}; // PtLfo, SyncFm, Vco1, Vco2, MixVcf, Vcf, Vca, Assign
        int editRotaryPos = 0;

        // Live audio, 10-voice VOP3 telemetry, and real-time waveform scope
        float peakL = 0.0f;
        float peakR = 0.0f;
        std::array<float, 10> voiceLevels{};
        std::array<float, openan1x::AN1xBoard::kScopeSize> scope{};

        // Live MDSP FX summary synced from AN1x Edit Buffer
        uint8_t variType = 0;
        uint8_t variWet  = 0;
        uint8_t delayLvl = 0;
        uint8_t revLvl   = 0;
    };

    OpenAN1xProcessor();
    ~OpenAN1xProcessor() override = default;

    // AudioProcessor overrides
    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "OpenAM-AN1x"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 4.0; }

    int getNumPrograms() override { return 128; }
    int getCurrentProgram() override;
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // Thread-safe UI -> Hardware actions
    bool loadRomFromFile(const juce::File& file, bool persistPath = true);
    bool loadSysexFromFile(const juce::File& file);
    void setPanelSwitch(openan1x::AN1xBoard::SwitchId sw, bool pressed);
    void setEditRotaryPosition(int pos0to5);
    void triggerSceneControlMorph();
    void setHardwareKnob(int knob0to7, float norm0to1);
    void setPitchBendWheel(float normMinus1ToPlus1);
    void setModWheel(float norm0to1);
    void setRibbonController(float x0to1, float z0to1, bool touched);
    void triggerFactoryReset();
    void triggerDiagnosticMode();
    void triggerAuditionChord(bool down);
    void sendAllNotesOff();
    void sendVirtualMidi(const juce::MidiMessage& msg);

    std::vector<juce::String> getAllVoiceNames() const;
    UiSnapshot getUiSnapshot() const;

    juce::AudioProcessorValueTreeState apvts;
    juce::MidiKeyboardState keyboardState;

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

private:
    mutable std::mutex boardMutex_;
    openan1x::AN1xBoard board_;

    std::array<float, 8> lastKnobSent_{ 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f };
    int  editRotaryPos_ = 0;
    bool auditionDown_ = false;

    mutable std::mutex snapMutex_;
    UiSnapshot snapshot_;
    juce::String loadedRomPath_;
    juce::String statusToast_;
    int toastFramesRemaining_ = 0;

    void autoDiscoverAndLoadRom();
    bool tryLoadRomBytesFromFile(const juce::File& file, std::vector<uint8_t>& outBytes, juce::String& outName);
    void saveRomPathConfig(const juce::String& path);
    juce::File getRomConfigFile() const;
    void refreshSnapshotLocked();
    void setToastLocked(const juce::String& msg);
    void advanceOfflineMsLocked(double ms);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(OpenAN1xProcessor)
};
