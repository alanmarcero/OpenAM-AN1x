/* SPDX-License-Identifier: MPL-2.0 */
#pragma once

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include "hw/AN1xBoard.h"
#include "suite/AbSlots.h"
#include "suite/AnalogUnisonEnsemble.h"
#include "suite/ExtendedSettings.h"
#include "suite/ExtendedSettingsDialog.h"
#include "suite/LastSessionState.h"
#include "suite/LockFreeQueue.h"
#include "suite/MidiCcMapping.h"
#include "suite/MidiOutFramer.h"
#include "suite/ParameterUndo.h"
#include "suite/PatchBankManager.h"
#include "suite/SafetyLimiter.h"
#include "suite/StandaloneAudioBridge.h"

#include <array>
#include <atomic>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

class OpenAN1xProcessor : public juce::AudioProcessor, private juce::Timer {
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

        bool ledScene1 = true;
        bool ledScene2 = false;
        std::array<bool, 8> ledKnobGroup{};
        int editRotaryPos = 0;

        float peakL = 0.0f;
        float peakR = 0.0f;
        float limiterGrDb = 0.0f;
        bool clipped = false;
        float cpuLoadPct = 0.0f;
        float pitchBend = 0.0f;
        float modWheel = 0.0f;
        float ribbonX = 0.5f;
        float ribbonZ = 0.0f;
        bool ribbonTouched = false;
        std::array<float, 10> voiceLevels{};
        int activeVoices = 0;
        std::array<float, openan1x::AN1xBoard::kScopeSize> scope{};

        uint8_t variType = 0;
        uint8_t variWet  = 0;
        uint8_t delayLvl = 0;
        uint8_t revLvl   = 0;
    };

    struct UiSnapshotPod {
        char lcdText[20]{};
        std::array<std::array<uint8_t, 8>, 8> cgram{};
        bool displayOn = false;
        bool romLoaded = false;
        bool dualVop3  = true;
        int currentVoice = 0;
        char currentVoiceName[24]{};
        char romFilename[96]{};
        char statusToast[128]{};
        bool ledScene1 = true;
        bool ledScene2 = false;
        std::array<bool, 8> ledKnobGroup{};
        int editRotaryPos = 0;
        float peakL = 0.0f;
        float peakR = 0.0f;
        float limiterGrDb = 0.0f;
        bool clipped = false;
        float cpuLoadPct = 0.0f;
        float pitchBend = 0.0f;
        float modWheel = 0.0f;
        float ribbonX = 0.5f;
        float ribbonZ = 0.0f;
        bool ribbonTouched = false;
        std::array<float, 10> voiceLevels{};
        int activeVoices = 0;
        std::array<float, openan1x::AN1xBoard::kScopeSize> scope{};
        uint8_t variType = 0;
        uint8_t variWet  = 0;
        uint8_t delayLvl = 0;
        uint8_t revLvl   = 0;
    };

    OpenAN1xProcessor();
    ~OpenAN1xProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    void reset() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "OpenAM-AN1x"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    // AEG Release 127 (60 dB in 71.6 s) through the MDSP delay and reverb at maximum ends 125.1 s after note-off.
    double getTailLengthSeconds() const override { return 130.0; }

    int getNumPrograms() override { return 128; }
    int getCurrentProgram() override;
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // UI -> Hardware actions (lock-free on audio path)
    bool loadRomFromFile(const juce::File& file, bool persistPath = true, bool seedDefaultBank = true);
    bool loadSysexFromFile(const juce::File& file);
    bool loadAn1File(const juce::File& file);
    bool exportCurrentVoiceSysex(const juce::File& file);
    bool exportSramBackup(const juce::File& file);
    bool importSramBackup(const juce::File& file);
    void setPanelSwitch(openan1x::AN1xBoard::SwitchId sw, bool pressed);
    void setEditRotaryPosition(int pos0to5);
    void triggerSceneControlMorph();
    void triggerSceneStorePrompt(int scene1or2);
    void triggerFirmwareSceneSwapPrompt();
    void triggerDemoMode();
    void copyScene1To2();
    void swapScenes();
    void setHardwareKnob(int knob0to7, float norm0to1);
    void setPitchBendWheel(float normMinus1ToPlus1);
    void setModWheel(float norm0to1);
    void setRibbonController(float x0to1, float z0to1, bool touched);
    void triggerFactoryReset();
    void triggerDiagnosticMode();
    void triggerAuditionChord(bool down);
    void sendAllNotesOff();
    void sendVirtualMidi(const juce::MidiMessage& msg);

    // Direct SRAM edit-buffer helpers for Phase 3 Free EG / Mod Matrix / Step Seq overlay
    uint8_t readEditBufferByte(size_t relOffset) const;
    void writeEditBufferByte(size_t relOffset, uint8_t val);

    // Optional Bi-Directional Hardware MIDI Link ("AN Link") & Expanded Polyphony (3x 10-voice boards = 30 voices)
    static constexpr int kNumBoards = openan1x::BoardVoiceRouter::kMaxBoards;
    static constexpr int kExtraBoards = kNumBoards - 1;
    bool setHardwareMidiLink(const juce::String& deviceId);
    juce::String hardwareMidiLinkName() const;
    void setExpandedPolyphony(bool enable);
    bool isExpandedPolyphony() const noexcept { return expandedPoly_.load(std::memory_order_relaxed); }
    uint64_t getExtraBoardRenderedSamples(int extraIdx) const noexcept;

    std::vector<juce::String> getAllVoiceNames() const;
    UiSnapshot getUiSnapshot() const;
    suite::HardwareRomInfo buildHardwareRomInfo() const;

    // Shared Suite API
    MidiCcMapping& midiCc() { return midiCc_; }
    const suite::ExtendedSettings& getExtendedSettings() const noexcept { return extSettings_; }
    void applyExtendedSettings(const suite::ExtendedSettings& next);
    suite::MtsEspClient& mtsClient() noexcept { return mtsEsp_; }
    suite::PatchBankManager& patchManager() noexcept { return patchManager_; }
    void rebuildPatchManagerBanks();
    bool loadPatchRecord(const suite::PatchRecord& rec);
    bool saveCurrentPatchToUserBank(const juce::String& name, const juce::String& bankId);
    void revertToSavedPatch();
    void initPatch();
    void mutateCurrentPatch(float amount);
    void copyPatchToClipboard();
    bool pastePatchFromClipboard();
    bool importPatchFile(const juce::File& file);
    bool exportPatchPackZip(const juce::File& destZip);
    bool createUserPatchBank(const juce::String& name);
    bool renameUserPatchBank(const juce::String& bankId, const juce::String& newName);
    bool duplicateUserPatchBank(const juce::String& bankId);
    bool deleteUserPatchBank(const juce::String& bankId);
    bool performUndo();
    bool performRedo();
    bool canUndo() const;
    bool canRedo() const;
    void selectAbSlot(int slot);
    void copyActiveAbSlot();
    int abActiveSlot() const noexcept { return abSlots_.activeSlot(); }
    bool isPatchDirty() const noexcept { return patchDirty_.load(std::memory_order_relaxed); }
    juce::File renderPreviewWav();
    juce::File renderStepSeqMidiClip();

    int savedEditorWidth() const noexcept { return savedEditorW_.load(std::memory_order_relaxed); }
    int savedEditorHeight() const noexcept { return savedEditorH_.load(std::memory_order_relaxed); }
    void setSavedEditorSize(int w, int h) noexcept {
        savedEditorW_.store(w, std::memory_order_relaxed);
        savedEditorH_.store(h, std::memory_order_relaxed);
    }

    juce::AudioProcessorValueTreeState apvts;
    juce::MidiKeyboardState keyboardState;

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

private:
    struct UiCmd {
        enum class Type : uint8_t { Knob, PitchBend, ModWheel, Ribbon, VirtualMidi, Panic } type = Type::Panic;
        int i1 = 0;
        float f1 = 0.0f;
        float f2 = 0.0f;
        uint8_t midiBytes[3]{};
        uint8_t midiLen = 0;
    };

    void timerCallback() override;
    void enqueueCmd(const UiCmd& cmd) noexcept;
    void drainUiCommandsLocked();
    void emitMidiClockIfNeededLocked(int numSamples, double bpm, bool playing);
    void autoDiscoverAndLoadRom();
    bool tryLoadRomBytesFromFile(const juce::File& file, std::vector<uint8_t>& outBytes, juce::String& outName);
    void saveRomPathConfig(const juce::String& path);
    juce::File getRomConfigFile() const;
    void refreshSnapshotLocked();
    void setToastLocked(const juce::String& msg);
    void advanceOfflineMsLocked(double ms);
    void sendMidiChunkedLocked(const uint8_t* data, size_t len);
    bool loadVoiceIntoEditBuffer(const std::array<uint8_t, openan1x::AN1xBoard::kVoiceSramSize>& voice,
                                 int slot, const juce::String& name);
    juce::MemoryBlock capturePatchStateBlock(bool tryLock = false);
    void applyPatchStateBlock(const juce::MemoryBlock& mb, bool preserveLocked = false);

    struct ExtraBoardState {
        int syncSamples = 0;
        int tailSamples = 0;
        uint64_t renderedSamples = 0;
    };

    void syncExtraBoardsFromPrimaryLocked();
    void mirrorEditBufferToExtrasLocked();
    void markExtraSyncLocked(double ms) noexcept;
    void broadcastMidiToExtrasLocked(const uint8_t* data, size_t len, double syncMs = 40.0);
    void routeNoteLocked(const uint8_t raw[3], int note, uint8_t vel, bool isNoteOn);

    mutable std::mutex boardMutex_;
    openan1x::AN1xBoard board_;
    std::array<std::unique_ptr<openan1x::AN1xBoard>, kExtraBoards> extraBoards_{};
    std::array<ExtraBoardState, kExtraBoards> extraState_{};
    openan1x::BoardVoiceRouter voiceRouter_;
    std::array<std::vector<float>, kExtraBoards> expBufL_{};
    std::array<std::vector<float>, kExtraBoards> expBufR_{};
    std::array<uint64_t, 16> activeNotesChLo_{};
    std::array<uint64_t, 16> activeNotesChHi_{};
    void releaseTrackedNotesLocked(int channelFilter);
    std::atomic<bool> expandedPoly_{ true };
    std::unique_ptr<juce::MidiOutput> hwMidiLinkOut_;
    juce::String hwMidiLinkName_;

    MidiCcMapping midiCc_{ apvts };
    const MidiCcMapping::Entry* ccMasterGain_ = nullptr;
    const MidiCcMapping::Entry* ccFxEnabled_ = nullptr;
    const MidiCcMapping::Entry* ccModWheel_ = nullptr;
    const MidiCcMapping::Entry* ccRibbonX_ = nullptr;
    const MidiCcMapping::Entry* ccRibbonZ_ = nullptr;
    const MidiCcMapping::Entry* ccUnisonOn_ = nullptr;
    const MidiCcMapping::Entry* ccUnisonModel_ = nullptr;
    const MidiCcMapping::Entry* ccUnisonVoices_ = nullptr;
    const MidiCcMapping::Entry* ccUnisonDetune_ = nullptr;
    const MidiCcMapping::Entry* ccUnisonSpread_ = nullptr;
    const MidiCcMapping::Entry* ccUnisonBody_ = nullptr;
    const MidiCcMapping::Entry* ccUnisonVintage_ = nullptr;
    std::array<const MidiCcMapping::Entry*, 8> ccKnobs_{};
    uint64_t lastUndoHash_ = 0;
    suite::StateUndoManager undo_;
    suite::AbCompareSlots abSlots_;
    suite::ExtendedSettings extSettings_;
    mutable suite::TripleBuffer<suite::RtSettings> rtSettings_;
    suite::MtsEspClient mtsEsp_;
    suite::AnalogUnisonEnsemble analogUnison_;
    suite::SafetyLimiter safetyLimiter_;
    suite::MidiOutFramer<> midiOutFramer_;
    juce::MidiBuffer deferredMidi_;
    bool bypassReleaseQueued_ = false;
    suite::PatchBankManager patchManager_{ "OpenAM-AN1x" };
    juce::File userBanksRoot_;
    juce::MemoryBlock lastSavedBlock_;
    juce::MemoryBlock clipboardBlock_;

    std::array<std::atomic<float>*, 8> knobRawPtrs_{};
    std::atomic<float>* masterRawPtr_ = nullptr;
    std::atomic<float>* fxRawPtr_ = nullptr;
    std::array<float, 8> lastKnobSent_{ 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f };
    float lastModWheelSent_ = 0.0f;
    float lastRibbonXSent_ = 0.5f;
    float lastRibbonZSent_ = 0.0f;
    float pitchBendUi_ = 0.0f;
    float modWheelUi_ = 0.0f;
    float ribbonXUi_ = 0.5f;
    float ribbonZUi_ = 0.0f;
    bool ribbonTouchedUi_ = false;
    bool ribbonGestureOpen_ = false;
    int  editRotaryPos_ = 0;
    bool bundledVoiceActive_ = false;
    bool auditionDown_ = false;
    double sampleRate_ = 48000.0;
    bool hostWasPlaying_ = false;
    double midiClockPhase_ = 0.0;
    float lastCpuPct_ = 0.0f;

    struct VoiceNameCache {
        bool romLoaded = false;
        char names[128][12]{};
    };

    suite::SpscRing<UiCmd, 256> uiCmdFifo_;
    mutable suite::TripleBuffer<UiSnapshotPod> snapPodBuf_;
    mutable suite::TripleBuffer<VoiceNameCache> voiceNamesBuf_;
    std::atomic<int> currentProgramAtomic_{ 0 };
    uint64_t lastVoiceNamesHash_ = ~uint64_t(0);

    juce::String loadedRomPath_;
    char loadedRomFilename_[96]{};
    std::string loadedRomSha256_;
    uint32_t loadedRomCrc32_ = 0;
    char statusToastBuf_[128]{};
    int toastFramesRemaining_ = 0;
    std::atomic<bool> patchDirty_{ false };
    std::atomic<int> savedEditorW_{ 0 };
    std::atomic<int> savedEditorH_{ 0 };

    suite::LastSessionState lastSession_{ *this, "OpenAM-AN1x" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(OpenAN1xProcessor)
};
