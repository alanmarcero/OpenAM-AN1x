/* SPDX-License-Identifier: MPL-2.0 */
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <algorithm>
#include <cmath>
#include <cstring>

juce::AudioProcessorValueTreeState::ParameterLayout OpenAN1xProcessor::createParameterLayout() {
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"master_volume", 1}, "Master Volume",
        juce::NormalisableRange<float>(0.0f, 1.5f, 0.01f), 1.0f));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"fx_enabled", 1}, "MDSP Effects", true));
    for (int i = 0; i < 8; ++i) {
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{"knob_" + juce::String(i + 1), 1},
            "Control Knob " + juce::String(i + 1),
            juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.5f));
    }
    return { params.begin(), params.end() };
}

OpenAN1xProcessor::OpenAN1xProcessor()
    : AudioProcessor(BusesProperties()
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      apvts(*this, nullptr, "PARAMS", createParameterLayout())
{
    autoDiscoverAndLoadRom();
    std::lock_guard<std::mutex> lock(boardMutex_);
    refreshSnapshotLocked();
}

bool OpenAN1xProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    return layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

void OpenAN1xProcessor::prepareToPlay(double sampleRate, int) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    board_.setHostSampleRate(sampleRate);
}

void OpenAN1xProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) {
    juce::ScopedNoDenormals noDenormals;
    buffer.clear();

    const int numSamples = buffer.getNumSamples();
    if (numSamples <= 0) return;

    // Merge on-screen keyboard MIDI events into incoming MIDI buffer
    keyboardState.processNextMidiBuffer(midiMessages, 0, numSamples, true);

    const float masterGain = apvts.getRawParameterValue("master_volume")->load();
    const bool  fxEnabled  = apvts.getRawParameterValue("fx_enabled")->load() > 0.5f;

    float* outL = buffer.getWritePointer(0);
    float* outR = (buffer.getNumChannels() > 1) ? buffer.getWritePointer(1) : outL;

    std::lock_guard<std::mutex> lock(boardMutex_);
    board_.setMasterGain(masterGain);
    board_.setEffectsEnabled(fxEnabled);

    // Sync any DAW-automated Control Knob changes into hardware 10-bit ADC
    for (int i = 0; i < 8; ++i) {
        float v = apvts.getRawParameterValue("knob_" + juce::String(i + 1))->load();
        if (std::fabs(v - lastKnobSent_[size_t(i)]) > 0.002f) {
            lastKnobSent_[size_t(i)] = v;
            board_.setKnob(i, v);
        }
    }

    // Feed MIDI events at sample-accurate boundaries straight into H8/3002 SCI1 UART
    int cursor = 0;
    for (const auto metadata : midiMessages) {
        int evPos = std::clamp(metadata.samplePosition, cursor, numSamples);
        if (evPos > cursor) {
            board_.renderAudio(outL + cursor, outR + cursor, evPos - cursor);
            cursor = evPos;
        }
        auto msg = metadata.getMessage();
        if (msg.getRawDataSize() > 0) {
            board_.sendMidiMessage(msg.getRawData(), size_t(msg.getRawDataSize()));
        }
    }
    if (cursor < numSamples) {
        board_.renderAudio(outL + cursor, outR + cursor, numSamples - cursor);
    }

    // Forward any MIDI bytes emitted by AN1x OS back to host MIDI output
    midiMessages.clear();
    auto midiOut = board_.drainMidiOut();
    if (!midiOut.empty()) {
        // Group SysEx or short channel messages cleanly
        if (midiOut.front() == 0xF0 && midiOut.back() == 0xF7) {
            midiMessages.addEvent(juce::MidiMessage(midiOut.data(), int(midiOut.size())), 0);
        }
    }

    board_.decayMeters();

    if (toastFramesRemaining_ > 0) {
        toastFramesRemaining_ = std::max(0, toastFramesRemaining_ - numSamples);
        if (toastFramesRemaining_ == 0) statusToast_.clear();
    }

    refreshSnapshotLocked();
}

int OpenAN1xProcessor::getCurrentProgram() {
    std::lock_guard<std::mutex> lock(boardMutex_);
    return board_.getCurrentVoiceNumber();
}

void OpenAN1xProcessor::setCurrentProgram(int index) {
    int idx = std::clamp(index, 0, 127);
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        if (!board_.isRomLoaded()) return;
        const uint8_t pc[2] = { 0xC0, uint8_t(idx) };
        board_.sendMidiMessage(pc, 2);
        advanceOfflineMsLocked(380.0);
        refreshSnapshotLocked();
    }
    updateHostDisplay(ChangeDetails().withProgramChanged(true).withNonParameterStateChanged(true));
}

const juce::String OpenAN1xProcessor::getProgramName(int index) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    if (!board_.isRomLoaded()) {
        return juce::String::formatted("%03d (No ROM)", std::clamp(index, 0, 127) + 1);
    }
    int idx = std::clamp(index, 0, 127);
    return juce::String::formatted("%03d %s", idx + 1, board_.getVoiceName(idx).c_str()).trimEnd();
}

std::vector<juce::String> OpenAN1xProcessor::getAllVoiceNames() const {
    std::lock_guard<std::mutex> lock(boardMutex_);
    std::vector<juce::String> names;
    names.reserve(128);
    for (int i = 0; i < 128; ++i) {
        if (board_.isRomLoaded()) {
            names.push_back(juce::String::formatted("%03d  %s", i + 1, board_.getVoiceName(i).c_str()).trimEnd());
        } else {
            names.push_back(juce::String::formatted("%03d  ---", i + 1));
        }
    }
    return names;
}

void OpenAN1xProcessor::getStateInformation(juce::MemoryBlock& destData) {
    juce::ValueTree root("OpenAN1xState");
    root.addChild(apvts.copyState(), -1, nullptr);

    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        const auto& sram = board_.getSram();
        root.setProperty("sram", juce::Base64::toBase64(sram.data(), sram.size()), nullptr);
        root.setProperty("romPath", loadedRomPath_, nullptr);
        root.setProperty("voice", board_.getCurrentVoiceNumber(), nullptr);
    }

    if (auto xml = root.createXml()) {
        copyXmlToBinary(*xml, destData);
    }
}

void OpenAN1xProcessor::setStateInformation(const void* data, int sizeInBytes) {
    auto xml = getXmlFromBinary(data, sizeInBytes);
    if (!xml) return;
    auto root = juce::ValueTree::fromXml(*xml);
    if (!root.isValid()) return;

    auto paramsTree = root.getChildWithName(apvts.state.getType());
    if (paramsTree.isValid()) {
        apvts.replaceState(paramsTree);
    }

    juce::String savedRom = root.getProperty("romPath").toString();
    bool needLoad = false;
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        needLoad = savedRom.isNotEmpty() && (!board_.isRomLoaded() || savedRom != loadedRomPath_);
    }
    if (needLoad) {
        juce::File f(savedRom);
        if (f.existsAsFile()) loadRomFromFile(f, false);
    }

    juce::String sramB64 = root.getProperty("sram").toString();
    if (sramB64.isNotEmpty()) {
        juce::MemoryOutputStream mos;
        if (juce::Base64::convertFromBase64(mos, sramB64) && mos.getDataSize() == openan1x::AN1xBoard::kSramSize) {
            std::lock_guard<std::mutex> lock(boardMutex_);
            board_.loadSram(static_cast<const uint8_t*>(mos.getData()), mos.getDataSize());
            editRotaryPos_ = 0;
            if (board_.isRomLoaded()) {
                board_.reset(true); // preserve restored NVRAM
                board_.bootToReady(265000);
                int voice = int(root.getProperty("voice", 0));
                if (voice >= 0 && voice < 128) {
                    const uint8_t pc[2] = { 0xC0, uint8_t(voice) };
                    board_.sendMidiMessage(pc, 2);
                    advanceOfflineMsLocked(350.0);
                }
            }
            refreshSnapshotLocked();
        }
    }
}

juce::File OpenAN1xProcessor::getRomConfigFile() const {
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("OpenAM-AN1x")
        .getChildFile("rom_path.txt");
}

void OpenAN1xProcessor::saveRomPathConfig(const juce::String& path) {
    auto cfg = getRomConfigFile();
    cfg.getParentDirectory().createDirectory();
    cfg.replaceWithText(path);
}

bool OpenAN1xProcessor::tryLoadRomBytesFromFile(const juce::File& file,
                                                std::vector<uint8_t>& outBytes,
                                                juce::String& outName) {
    if (!file.existsAsFile()) return false;

    auto isValidAn1xRom = [](const uint8_t* data, size_t sz) -> bool {
        if (sz != openan1x::AN1xBoard::kRomSize) return false;
        uint32_t beVec = (uint32_t(data[0]) << 24) | (uint32_t(data[1]) << 16) |
                         (uint32_t(data[2]) << 8)  | uint32_t(data[3]);
        uint32_t swVec = (uint32_t(data[1]) << 24) | (uint32_t(data[0]) << 16) |
                         (uint32_t(data[3]) << 8)  | uint32_t(data[2]);
        bool okBe = (beVec >= 0x000100u && beVec < 0x004000u && (beVec & 1u) == 0);
        bool okSw = (swVec >= 0x000100u && swVec < 0x004000u && (swVec & 1u) == 0);
        return okBe || okSw;
    };

    if (file.hasFileExtension(".zip")) {
        juce::ZipFile zip(file);
        for (int i = 0; i < zip.getNumEntries(); ++i) {
            auto* entry = zip.getEntry(i);
            if (!entry || entry->uncompressedSize != int64_t(openan1x::AN1xBoard::kRomSize)) continue;
            if (auto stream = std::unique_ptr<juce::InputStream>(zip.createStreamForEntry(i))) {
                std::vector<uint8_t> buf(openan1x::AN1xBoard::kRomSize);
                if (stream->read(buf.data(), int(buf.size())) == int(buf.size()) &&
                    isValidAn1xRom(buf.data(), buf.size())) {
                    outBytes = std::move(buf);
                    outName  = entry->filename.fromLastOccurrenceOf("/", false, false);
                    return true;
                }
            }
        }
        return false;
    }

    if (file.getSize() == int64_t(openan1x::AN1xBoard::kRomSize)) {
        juce::MemoryBlock mb;
        if (file.loadFileAsData(mb) && mb.getSize() == openan1x::AN1xBoard::kRomSize) {
            const auto* bytes = static_cast<const uint8_t*>(mb.getData());
            if (isValidAn1xRom(bytes, mb.getSize())) {
                outBytes.assign(bytes, bytes + mb.getSize());
                outName = file.getFileName();
                return true;
            }
        }
    }
    return false;
}

bool OpenAN1xProcessor::loadRomFromFile(const juce::File& file, bool persistPath) {
    std::vector<uint8_t> bytes;
    juce::String entryName;
    if (!tryLoadRomBytesFromFile(file, bytes, entryName)) {
        std::lock_guard<std::mutex> lock(boardMutex_);
        setToastLocked("Invalid ROM: need 1 MB Yamaha AN1x .bin or .zip");
        refreshSnapshotLocked();
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        if (!board_.loadRom(bytes.data(), bytes.size())) return false;
        editRotaryPos_ = 0;
        loadedRomPath_ = file.getFullPathName();
        if (persistPath) saveRomPathConfig(loadedRomPath_);
        // Boot AN1x OS v1.04 cleanly to Voice Play ('Relaxx 001')
        board_.bootToReady(265000);
        if (persistPath) setToastLocked("Loaded AN1x ROM: " + entryName);
        refreshSnapshotLocked();
    }
    return true;
}

void OpenAN1xProcessor::autoDiscoverAndLoadRom() {
    auto cfg = getRomConfigFile();
    if (cfg.existsAsFile()) {
        juce::File saved(cfg.loadFileAsString().trim());
        if (saved.existsAsFile() && loadRomFromFile(saved, false)) return;
    }

    std::vector<juce::File> searchDirs = {
        juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("OpenAM-AN1x").getChildFile("ROMs"),
        juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("OpenAN1x").getChildFile("ROMs"),
        juce::File::getSpecialLocation(juce::File::userHomeDirectory).getChildFile("Downloads"),
        juce::File::getSpecialLocation(juce::File::currentExecutableFile).getParentDirectory(),
    };

    for (const auto& dir : searchDirs) {
        if (!dir.isDirectory()) continue;
        for (const auto& pattern : { "*AN1x*.bin", "*AN1X*.bin", "*an1x*.bin", "*AN1x*.zip", "*AN1X*.zip", "*an1x*.zip" }) {
            auto files = dir.findChildFiles(juce::File::findFiles, true, pattern);
            for (const auto& f : files) {
                if (loadRomFromFile(f, false)) return;
            }
        }
    }
}

bool OpenAN1xProcessor::loadSysexFromFile(const juce::File& file) {
    juce::MemoryBlock mb;
    if (!file.existsAsFile() || !file.loadFileAsData(mb) || mb.getSize() < 6) return false;
    const auto* bytes = static_cast<const uint8_t*>(mb.getData());
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        if (!board_.isRomLoaded()) {
            setToastLocked("Load AN1x ROM before importing .syx");
            refreshSnapshotLocked();
            return false;
        }
        size_t pos = 0;
        while (pos < mb.getSize()) {
            size_t chunk = std::min<size_t>(128, mb.getSize() - pos);
            board_.sendMidiMessage(bytes + pos, chunk);
            advanceOfflineMsLocked(20.0);
            pos += chunk;
        }
        advanceOfflineMsLocked(120.0);
        setToastLocked("Imported SysEx: " + file.getFileName());
        refreshSnapshotLocked();
    }
    updateHostDisplay(ChangeDetails().withNonParameterStateChanged(true));
    return true;
}

void OpenAN1xProcessor::advanceOfflineMsLocked(double ms) {
    int n = int(std::lround(ms * openan1x::AN1xBoard::kInternalSr * 0.001));
    float l = 0.0f, r = 0.0f;
    for (int i = 0; i < n; ++i) {
        board_.stepSample48k(l, r);
    }
}

void OpenAN1xProcessor::setPanelSwitch(openan1x::AN1xBoard::SwitchId sw, bool pressed) {
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        if (!board_.isRomLoaded()) return;
        board_.setPanelSwitch(sw, pressed);
        // Step a brief hardware debounce slice so presses respond immediately even if audio is paused
        advanceOfflineMsLocked(pressed ? 45.0 : 35.0);
        refreshSnapshotLocked();
    }
    if (!pressed) {
        updateHostDisplay(ChangeDetails().withProgramChanged(true).withNonParameterStateChanged(true));
    }
}

void OpenAN1xProcessor::setEditRotaryPosition(int pos0to5) {
    const int clamped = std::clamp(pos0to5, 0, 5);
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        editRotaryPos_ = clamped;
        if (!board_.isRomLoaded()) {
            refreshSnapshotLocked();
            return;
        }
        // Latch selected contact on the physical 6-position wafer switch (col 7 bits 2..7)
        board_.setRotaryPosition(clamped);
        advanceOfflineMsLocked(35.0);
        refreshSnapshotLocked();
    }
    updateHostDisplay(ChangeDetails().withNonParameterStateChanged(true));
}

void OpenAN1xProcessor::triggerSceneControlMorph() {
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        if (!board_.isRomLoaded()) return;
        // Yamaha AN1x engages Scene Control (Mod-Wheel Morph) on simultaneous Scene 1 + Scene 2 press
        board_.setPanelSwitch(openan1x::AN1xBoard::SwitchId::Scene1, true);
        board_.setPanelSwitch(openan1x::AN1xBoard::SwitchId::Scene2, true);
        advanceOfflineMsLocked(45.0);
        board_.setPanelSwitch(openan1x::AN1xBoard::SwitchId::Scene1, false);
        board_.setPanelSwitch(openan1x::AN1xBoard::SwitchId::Scene2, false);
        advanceOfflineMsLocked(35.0);
        refreshSnapshotLocked();
    }
    updateHostDisplay(ChangeDetails().withNonParameterStateChanged(true));
}

void OpenAN1xProcessor::setHardwareKnob(int knob0to7, float norm0to1) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    if (!board_.isRomLoaded()) return;
    int k = std::clamp(knob0to7, 0, 7);
    lastKnobSent_[size_t(k)] = norm0to1;
    board_.setKnob(k, norm0to1);
    refreshSnapshotLocked();
}

void OpenAN1xProcessor::setPitchBendWheel(float normMinus1ToPlus1) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    if (!board_.isRomLoaded()) return;
    board_.setPitchBend(normMinus1ToPlus1);
    // Also send MIDI pitch bend directly for zero-latency DAW/UI feel
    int val14 = std::clamp(int(std::lround((normMinus1ToPlus1 * 0.5f + 0.5f) * 16383.0f)), 0, 16383);
    const uint8_t pb[3] = { 0xE0, uint8_t(val14 & 0x7F), uint8_t((val14 >> 7) & 0x7F) };
    board_.sendMidiMessage(pb, 3);
}

void OpenAN1xProcessor::setModWheel(float norm0to1) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    if (!board_.isRomLoaded()) return;
    board_.setModWheel(norm0to1);
    uint8_t ccVal = uint8_t(std::clamp(int(std::lround(norm0to1 * 127.0f)), 0, 127));
    const uint8_t mw[3] = { 0xB0, 1, ccVal };
    board_.sendMidiMessage(mw, 3);
}

void OpenAN1xProcessor::setRibbonController(float x0to1, float z0to1, bool touched) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    if (!board_.isRomLoaded()) return;
    board_.setRibbon(x0to1, z0to1, touched);
}

void OpenAN1xProcessor::triggerFactoryReset() {
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        if (!board_.isRomLoaded()) return;
        board_.factoryReset();
        editRotaryPos_ = 0;
        board_.bootToReady(265000);
        setToastLocked("Factory SRAM Restored (128 Voices)");
        refreshSnapshotLocked();
    }
    updateHostDisplay(ChangeDetails().withProgramChanged(true).withNonParameterStateChanged(true));
}

void OpenAN1xProcessor::triggerDiagnosticMode() {
    std::lock_guard<std::mutex> lock(boardMutex_);
    if (!board_.isRomLoaded()) return;
    board_.bootDiagnosticMode();
    editRotaryPos_ = 0;
    setToastLocked("Yamaha AN1x Diagnostic Test Mode (0 + - + +)");
    refreshSnapshotLocked();
}

void OpenAN1xProcessor::triggerAuditionChord(bool down) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    if (!board_.isRomLoaded()) return;
    auditionDown_ = down;
    static constexpr uint8_t kChord[4] = { 57, 64, 67, 72 }; // Am7 lush voicing
    for (uint8_t n : kChord) {
        const uint8_t msg[3] = { uint8_t(down ? 0x90 : 0x80), n, uint8_t(down ? 108 : 0) };
        board_.sendMidiMessage(msg, 3);
    }
}

void OpenAN1xProcessor::sendAllNotesOff() {
    std::lock_guard<std::mutex> lock(boardMutex_);
    if (!board_.isRomLoaded()) return;
    const uint8_t ano[3] = { 0xB0, 123, 0 };
    board_.sendMidiMessage(ano, 3);
    setToastLocked("All Notes Off");
    refreshSnapshotLocked();
}

void OpenAN1xProcessor::sendVirtualMidi(const juce::MidiMessage& msg) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    if (!board_.isRomLoaded()) return;
    if (msg.getRawDataSize() > 0) {
        board_.sendMidiMessage(msg.getRawData(), size_t(msg.getRawDataSize()));
    }
}

void OpenAN1xProcessor::setToastLocked(const juce::String& msg) {
    statusToast_ = msg;
    toastFramesRemaining_ = int(getSampleRate() > 0 ? getSampleRate() * 3.0 : 144000.0);
}

void OpenAN1xProcessor::refreshSnapshotLocked() {
    UiSnapshot s;
    s.romLoaded        = board_.isRomLoaded();
    s.dualVop3         = board_.getDualVop3Flag() != 0;
    s.displayOn        = board_.getLcd().isDisplayOn();
    s.lcdText          = s.romLoaded ? juce::String(board_.getLcdText()) : juce::String("LOAD AN1x ROM  ");
    for (int ch = 0; ch < 8; ++ch) {
        for (int row = 0; row < 8; ++row) {
            s.cgram[size_t(ch)][size_t(row)] = board_.getLcd().getCgram(uint8_t(ch * 8 + row));
        }
    }
    s.currentVoice     = board_.getCurrentVoiceNumber();
    s.currentVoiceName = s.romLoaded ? juce::String(board_.getCurrentVoiceName()).trimEnd() : juce::String("---");
    s.romFilename      = juce::File(loadedRomPath_).getFileName();
    s.statusToast      = statusToast_;

    s.ledScene1 = s.romLoaded && board_.isLedLit(openan1x::AN1xBoard::LedId::Scene1);
    s.ledScene2 = s.romLoaded && board_.isLedLit(openan1x::AN1xBoard::LedId::Scene2);
    static constexpr openan1x::AN1xBoard::LedId kGroupLeds[8] = {
        openan1x::AN1xBoard::LedId::PtLfo,  openan1x::AN1xBoard::LedId::SyncFm,
        openan1x::AN1xBoard::LedId::Vco1,   openan1x::AN1xBoard::LedId::Vco2,
        openan1x::AN1xBoard::LedId::MixVcf, openan1x::AN1xBoard::LedId::Vcf,
        openan1x::AN1xBoard::LedId::Vca,    openan1x::AN1xBoard::LedId::Assign
    };
    for (int i = 0; i < 8; ++i) {
        s.ledKnobGroup[size_t(i)] = s.romLoaded && board_.isLedLit(kGroupLeds[i]);
    }
    if (board_.isRomLoaded()) {
        const int hwRotary = board_.getRotaryPosition();
        editRotaryPos_ = (hwRotary >= 0) ? hwRotary : 0;
    }
    s.editRotaryPos = editRotaryPos_;

    s.peakL = board_.getPeakL();
    s.peakR = board_.getPeakR();
    for (int v = 0; v < 10; ++v) {
        s.voiceLevels[size_t(v)] = board_.getVoiceLevel(v);
    }
    board_.copyScopeSamples(s.scope.data(), openan1x::AN1xBoard::kScopeSize);

    const auto& fx = board_.getMdsp().getParams();
    s.variType = fx.variType;
    s.variWet  = fx.variWet;
    s.delayLvl = fx.delayLvl;
    s.revLvl   = fx.revLvl;

    std::lock_guard<std::mutex> sl(snapMutex_);
    snapshot_ = std::move(s);
}

OpenAN1xProcessor::UiSnapshot OpenAN1xProcessor::getUiSnapshot() const {
    std::lock_guard<std::mutex> sl(snapMutex_);
    return snapshot_;
}

juce::AudioProcessorEditor* OpenAN1xProcessor::createEditor() {
    return new OpenAN1xEditor(*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new OpenAN1xProcessor();
}
