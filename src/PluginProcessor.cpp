/* SPDX-License-Identifier: MPL-2.0 */
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "AN1xPresets.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <numeric>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <avrt.h>
#endif

#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
#include <immintrin.h>
#define OPENAM_CPU_PAUSE() _mm_pause()
#endif
#if (defined(__aarch64__) || defined(_M_ARM64)) && !defined(OPENAM_CPU_PAUSE)
#define OPENAM_CPU_PAUSE() __asm__ __volatile__("yield")
#endif
#if !defined(OPENAM_CPU_PAUSE)
#define OPENAM_CPU_PAUSE() std::atomic_signal_fence(std::memory_order_seq_cst)
#endif

namespace {

// Refcounted worker pool for secondary hardware boards; threads join in ~OpenAN1xProcessor
// rather than a static destructor so VST3 unload never blocks under the Windows loader lock.
struct BoardRenderJob {
    void (*fn)(void*) noexcept = nullptr;
    void* ctx = nullptr;
    std::atomic<int>* remaining = nullptr;
};

struct ExtraBoardJobCtx {
    openan1x::AN1xBoard* board = nullptr;
    float* dstL = nullptr;
    float* dstR = nullptr;
    int numSamples = 0;
};

void runExtraBoardJob(void* rawCtx) noexcept {
    auto* ctx = static_cast<ExtraBoardJobCtx*>(rawCtx);
    ctx->board->renderAudio(ctx->dstL, ctx->dstR, ctx->numSamples);
}

struct MultiBoardPool {
    static constexpr size_t kQueueCap = 64;
    std::atomic<uint32_t> queueLock{ 0 };
    std::array<BoardRenderJob*, kQueueCap> queue{};
    size_t head = 0;
    size_t tail = 0;
    std::atomic<int> queuedCount{ 0 };
    std::atomic<int> sleepingWorkers{ 0 };
    std::atomic<bool> stopping{ false };
    std::mutex wakeMutex;
    std::condition_variable wakeCv;
    std::array<std::thread, 2> workers{};
};

std::mutex gPoolLifecycleMutex;
int gPoolRefCount = 0;
MultiBoardPool* gMultiBoardPool = nullptr;

bool popAndRunBoardJob(MultiBoardPool& pool) noexcept {
    if (pool.queuedCount.load(std::memory_order_acquire) <= 0)
        return false;
    while (pool.queueLock.exchange(1u, std::memory_order_acquire) != 0u)
        OPENAM_CPU_PAUSE();
    BoardRenderJob* job = nullptr;
    if (pool.queuedCount.load(std::memory_order_relaxed) > 0) {
        job = pool.queue[pool.head];
        pool.head = (pool.head + 1u) % MultiBoardPool::kQueueCap;
        pool.queuedCount.fetch_sub(1, std::memory_order_release);
    }
    pool.queueLock.store(0u, std::memory_order_release);
    if (job == nullptr)
        return false;
    job->fn(job->ctx);
    job->remaining->fetch_sub(1, std::memory_order_acq_rel);
    return true;
}

static constexpr const char* kKnobIds[8] = {
    "knob_1", "knob_2", "knob_3", "knob_4", "knob_5", "knob_6", "knob_7", "knob_8"
};

template <size_t N>
void copyStr(char (&dst)[N], const char* src) noexcept {
    if (src == nullptr) {
        dst[0] = '\0';
        return;
    }
    const size_t n = std::min(std::strlen(src), N - 1);
    std::memcpy(dst, src, n);
    dst[n] = '\0';
}

uint8_t an1xBulkChecksum(const uint8_t* data, size_t len) noexcept {
    uint32_t sum = 0;
    for (size_t i = 0; i < len; ++i) sum += data[i];
    return static_cast<uint8_t>((128u - (sum & 0x7Fu)) & 0x7Fu);
}

static constexpr const char* kBundledBankId = "alan_m_bank_a";
static constexpr const char* kBundledBankName = "Alan M Bank A";
static constexpr const char* kFactoryRomBankId = "rom_factory";
static constexpr size_t kAn1xBankSlots = 128u;
static constexpr size_t kAn1xCommonLen = 104u;
static constexpr size_t kAn1xFreeEgSramLen = 768u;
static constexpr size_t kAn1xFreeEgWireLen = kAn1xFreeEgSramLen * 2u;
static constexpr size_t kAn1xSceneLen = openan1x::AN1xBoard::kSceneSize;
static constexpr size_t kAn1xStepSeqLen = openan1x::AN1xBoard::kStepSeqSize;
static constexpr size_t kAn1xSramVoiceLen = openan1x::AN1xBoard::kVoiceSramSize;
static constexpr size_t kAn1xWireDataOffset = 9u;
static constexpr size_t kAn1xWireFrameLen = 1953u;
static constexpr size_t kAn1xVoiceNameLen = 10u;

const uint8_t* bundledVoiceFrame(int slot) noexcept {
    if (slot < 0 || static_cast<size_t>(slot) >= kAn1xBankSlots) return nullptr;
    if (an1xpresets::Alan_M_AN1x_Bank_A_syxSize != static_cast<int>(kAn1xBankSlots * kAn1xWireFrameLen))
        return nullptr;
    return reinterpret_cast<const uint8_t*>(an1xpresets::Alan_M_AN1x_Bank_A_syx)
           + static_cast<size_t>(slot) * kAn1xWireFrameLen;
}

juce::String parseVoiceName(const uint8_t* frame, int slot) {
    char buf[kAn1xVoiceNameLen + 1]{};
    for (size_t i = 0; i < kAn1xVoiceNameLen; ++i) {
        const uint8_t ch = frame[kAn1xWireDataOffset + i];
        buf[i] = (ch >= 0x20u && ch < 0x7Fu) ? static_cast<char>(ch) : ' ';
    }
    const auto trimmed = juce::String(buf, kAn1xVoiceNameLen).trim();
    return trimmed.isNotEmpty() ? trimmed : juce::String::formatted("Voice %03d", slot + 1);
}

juce::String categoryForBundledVoice(uint8_t catByte, const juce::String& name) {
    if (catByte == 5u) return "Bass";
    if (catByte == 11u) return "Lead";
    if (catByte == 18u) return "Pluck";
    return suite::mapNativeCategoryToStandard({}, name);
}

bool decodeUserVoiceFrame(const uint8_t* frame, std::array<uint8_t, kAn1xSramVoiceLen>& out) noexcept {
    if (frame == nullptr || frame[0] != 0xF0u || frame[kAn1xWireFrameLen - 1u] != 0xF7u) return false;
    if (frame[1] != 0x43u || (frame[2] & 0xF0u) != 0x00u || frame[3] != 0x5Cu) return false;
    if (frame[4] != 0x0Fu || frame[5] != 0x16u || frame[6] != 0x11u || frame[7] > 0x7Fu || frame[8] != 0x00u) return false;
    // AN1x v1.04 bulk checksum includes byte-count bytes frame[4..5].
    if (frame[kAn1xWireFrameLen - 2u] != an1xBulkChecksum(frame + 4, kAn1xWireFrameLen - 6u)) return false;

    const uint8_t* d = frame + kAn1xWireDataOffset;
    std::memcpy(out.data(), d, kAn1xCommonLen);
    for (size_t i = 0; i < kAn1xFreeEgSramLen; ++i) {
        const uint8_t msb = d[kAn1xCommonLen + 2u * i];
        const uint8_t lsb = d[kAn1xCommonLen + 2u * i + 1u];
        out[kAn1xCommonLen + i] = static_cast<uint8_t>(((msb & 1u) << 7) | (lsb & 0x7Fu));
    }
    constexpr size_t kS1Wire = kAn1xCommonLen + kAn1xFreeEgWireLen;
    constexpr size_t kS2Wire = kS1Wire + kAn1xSceneLen;
    constexpr size_t kSqWire = kS2Wire + kAn1xSceneLen;
    std::memcpy(out.data() + 0x0368u, d + kS1Wire, kAn1xSceneLen);
    std::memcpy(out.data() + 0x03DCu, d + kS2Wire, kAn1xSceneLen);
    std::memcpy(out.data() + 0x0450u, d + kSqWire, kAn1xStepSeqLen);
    return true;
}

void seedBundledBankIntoBoard(openan1x::AN1xBoard& board) {
    auto sram = board.getSram();
    if (sram.size() < openan1x::AN1xBoard::kSramSize) return;
    std::array<uint8_t, kAn1xSramVoiceLen> voice{};
    for (size_t i = 0; i < kAn1xBankSlots; ++i) {
        if (!decodeUserVoiceFrame(bundledVoiceFrame(static_cast<int>(i)), voice)) return;
        std::memcpy(sram.data() + i * kAn1xSramVoiceLen, voice.data(), kAn1xSramVoiceLen);
    }
    const uint8_t* v0 = sram.data();
    std::memcpy(sram.data() + openan1x::AN1xBoard::kEditBufOffset, v0 + 0x0000u, 0x0368u);
    std::memcpy(sram.data() + openan1x::AN1xBoard::kScene1Offset,  v0 + 0x0368u, kAn1xSceneLen);
    std::memcpy(sram.data() + openan1x::AN1xBoard::kScene2Offset,  v0 + 0x03DCu, kAn1xSceneLen);
    std::memcpy(sram.data() + openan1x::AN1xBoard::kStepSeqOffset, v0 + 0x0450u, kAn1xStepSeqLen);
    sram[0x02B6E5u] = 0x00u;
    board.loadSram(sram.data(), sram.size());
}

void sendProgramChange(openan1x::AN1xBoard& board, int slot) {
    const uint8_t pc[2] = { 0xC0u, static_cast<uint8_t>(slot & 0x7F) };
    board.sendMidiMessage(pc, 2);
    const int steps = static_cast<int>(std::lround(380.0 * openan1x::AN1xBoard::kInternalSr * 0.001));
    float l = 0.0f;
    float r = 0.0f;
    for (int i = 0; i < steps; ++i) board.stepSample48k(l, r);
}

// AN1x v1.04 has no single-frame edit-buffer bulk dump (11 <slot> 00 writes SRAM only),
// so stage in preferredSlot, trigger firmware reload via PC, then restore SRAM.
void loadVoiceViaScratchSlot(openan1x::AN1xBoard& board,
                             const std::array<uint8_t, kAn1xSramVoiceLen>& voice,
                             int preferredSlot) {
    // Bounce off the active slot first so firmware accepts PC preferredSlot and keeps its slot number.
    if (board.getCurrentVoiceNumber() == preferredSlot)
        sendProgramChange(board, preferredSlot ^ 1);
    const uint32_t base = static_cast<uint32_t>(preferredSlot) * static_cast<uint32_t>(kAn1xSramVoiceLen);
    std::array<uint8_t, kAn1xSramVoiceLen> saved{};
    for (size_t i = 0; i < kAn1xSramVoiceLen; ++i) {
        const uint32_t addr = base + static_cast<uint32_t>(i);
        saved[i] = board.readSram(addr);
        board.writeSram(addr, voice[i]);
    }
    sendProgramChange(board, preferredSlot);
    for (size_t i = 0; i < kAn1xSramVoiceLen; ++i)
        board.writeSram(base + static_cast<uint32_t>(i), saved[i]);
    board.getMdspMutable().clearAudioState();
}

suite::BankRecord buildBundledBank() {
    suite::BankRecord bank;
    bank.id = kBundledBankId;
    bank.name = kBundledBankName;
    bank.kind = suite::BankKind::Factory;
    bank.readOnly = true;
    bank.originalIndex = 0;
    if (bundledVoiceFrame(0) == nullptr) return bank;
    bank.patches.reserve(kAn1xBankSlots);
    for (int i = 0; i < static_cast<int>(kAn1xBankSlots); ++i) {
        const uint8_t* frame = bundledVoiceFrame(i);
        const juce::String voiceName = parseVoiceName(frame, i);
        suite::PatchRecord rec;
        rec.uri = juce::String(kBundledBankId) + "::" + juce::String::formatted("%03d", i + 1);
        rec.bankId = bank.id;
        rec.bankIndex = 0;
        rec.slotIndex = i;
        rec.name = juce::String::formatted("%03d ", i + 1) + voiceName;
        rec.stdCategory = categoryForBundledVoice(frame[kAn1xWireDataOffset + 0x0Au], voiceName);
        rec.readOnly = true;
        rec.contentHash = suite::fnv1a64(frame, kAn1xWireFrameLen);
        bank.patches.push_back(std::move(rec));
    }
    return bank;
}

} // namespace

juce::AudioProcessorValueTreeState::ParameterLayout OpenAN1xProcessor::createParameterLayout() {
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    auto pctFmt = [](float v, int) { return juce::String(juce::roundToInt(v * 100.0f)) + "%"; };
    auto pctParse01 = [](const juce::String& s) {
        const auto trimmed = s.trim();
        const float v = trimmed.retainCharacters("0123456789.-+").getFloatValue();
        if (trimmed.endsWithChar('%') || std::fabs(v) > 1.5f)
            return v * 0.01f;
        return trimmed.containsChar('.') ? v : v * 0.01f;
    };
    auto rawFloatParse = [](const juce::String& s) {
        return s.trim().retainCharacters("0123456789.-+").getFloatValue();
    };

    auto perf = std::make_unique<juce::AudioProcessorParameterGroup>("perf", "Master & Performance", "|");
    perf->addChild(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "master_volume", 1 }, "Master Volume",
        juce::NormalisableRange<float>(0.0f, 1.5f, 0.01f), 1.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(pctFmt).withValueFromStringFunction(pctParse01)));
    perf->addChild(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{ "fx_enabled", 1 }, "MDSP Effects", true));
    perf->addChild(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "mod_wheel", 1 }, "Modulation Wheel",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(pctFmt).withValueFromStringFunction(pctParse01)));
    perf->addChild(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "ribbon_x", 1 }, "Ribbon Controller X",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.5f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(pctFmt).withValueFromStringFunction(pctParse01)));
    perf->addChild(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "ribbon_z", 1 }, "Ribbon Controller Z",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(pctFmt).withValueFromStringFunction(pctParse01)));
    layout.add(std::move(perf));

    auto matrix = std::make_unique<juce::AudioProcessorParameterGroup>("knobs", "Control Matrix Knobs", "|");
    for (int i = 0; i < 8; ++i) {
        matrix->addChild(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{ kKnobIds[i], 1 },
            "Control Knob " + juce::String(i + 1),
            juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.5f,
            juce::AudioParameterFloatAttributes().withStringFromValueFunction(pctFmt).withValueFromStringFunction(pctParse01)));
    }
    layout.add(std::move(matrix));

    auto unison = std::make_unique<juce::AudioProcessorParameterGroup>("unison", "Analog Unison", "|");
    unison->addChild(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{ "openam_unison_on", 1 }, "Analog Unison", false));
    unison->addChild(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{ "openam_unison_model", 1 }, "Unison Model",
        juce::StringArray{ "Classic", "Analog 60%", "Analog Full" }, 1));
    unison->addChild(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID{ "openam_unison_voices", 1 }, "Unison Voices", 2, 12, 4));
    unison->addChild(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "openam_unison_detune", 1 }, "Unison Detune",
        juce::NormalisableRange<float>(0.0f, 50.0f, 0.1f), 14.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(
            [](float v, int) { return juce::String(v, 1) + " ct"; }).withValueFromStringFunction(rawFloatParse)));
    unison->addChild(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "openam_unison_spread", 1 }, "Unison Spread",
        juce::NormalisableRange<float>(0.0f, 100.0f, 0.1f), 75.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(
            [](float v, int) { return juce::String(juce::roundToInt(v)) + "%"; }).withValueFromStringFunction(rawFloatParse)));
    unison->addChild(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{ "openam_unison_body", 1 }, "Unison Body Anchor", true));
    unison->addChild(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{ "openam_unison_vintage", 1 }, "Unison Vintage Drift", true));
    layout.add(std::move(unison));
    return layout;
}

OpenAN1xProcessor::OpenAN1xProcessor()
    : AudioProcessor(BusesProperties()
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      apvts(*this, nullptr, "PARAMS", createParameterLayout()) {
    (void)suite::StandaloneAudioBridge::instance();
    {
        std::lock_guard<std::mutex> poolLock(gPoolLifecycleMutex);
        if (gPoolRefCount == 0) {
            gMultiBoardPool = new MultiBoardPool();
            MultiBoardPool* pool = gMultiBoardPool;
            size_t wIdx = 0;
            while (wIdx < pool->workers.size()) {
                pool->workers[wIdx] = std::thread([pool] {
                    juce::ScopedNoDenormals workerNoDenormals;
#ifdef _WIN32
                    DWORD mmcssTaskIdx = 0;
                    const HANDLE mmcssHandle = AvSetMmThreadCharacteristicsW(L"Pro Audio", &mmcssTaskIdx);
#endif
                    while (!pool->stopping.load(std::memory_order_acquire)) {
                        if (popAndRunBoardJob(*pool))
                            continue;
                        int spin = 0;
                        bool ranSpinJob = false;
                        while (spin < 512 && !pool->stopping.load(std::memory_order_relaxed)) {
                            if (popAndRunBoardJob(*pool)) {
                                ranSpinJob = true;
                                break;
                            }
                            OPENAM_CPU_PAUSE();
                            ++spin;
                        }
                        if (ranSpinJob || pool->stopping.load(std::memory_order_acquire))
                            continue;
                        std::unique_lock<std::mutex> lk(pool->wakeMutex);
                        pool->sleepingWorkers.fetch_add(1, std::memory_order_seq_cst);
                        pool->wakeCv.wait(lk, [pool] {
                            return pool->stopping.load(std::memory_order_acquire)
                                || pool->queuedCount.load(std::memory_order_acquire) > 0;
                        });
                        pool->sleepingWorkers.fetch_sub(1, std::memory_order_seq_cst);
                        lk.unlock();
                        while (popAndRunBoardJob(*pool)) {}
                    }
#ifdef _WIN32
                    if (mmcssHandle != nullptr)
                        AvRevertMmThreadCharacteristics(mmcssHandle);
#endif
                });
                ++wIdx;
            }
        }
        ++gPoolRefCount;
    }
    masterRawPtr_ = apvts.getRawParameterValue("master_volume");
    fxRawPtr_ = apvts.getRawParameterValue("fx_enabled");
    ccMasterGain_ = midiCc_.findEntry("master_volume");
    ccFxEnabled_ = midiCc_.findEntry("fx_enabled");
    ccModWheel_ = midiCc_.findEntry("mod_wheel");
    ccRibbonX_ = midiCc_.findEntry("ribbon_x");
    ccRibbonZ_ = midiCc_.findEntry("ribbon_z");
    ccUnisonOn_ = midiCc_.findEntry("openam_unison_on");
    ccUnisonModel_ = midiCc_.findEntry("openam_unison_model");
    ccUnisonVoices_ = midiCc_.findEntry("openam_unison_voices");
    ccUnisonDetune_ = midiCc_.findEntry("openam_unison_detune");
    ccUnisonSpread_ = midiCc_.findEntry("openam_unison_spread");
    ccUnisonBody_ = midiCc_.findEntry("openam_unison_body");
    ccUnisonVintage_ = midiCc_.findEntry("openam_unison_vintage");
    for (int i = 0; i < 8; ++i) {
        knobRawPtrs_[static_cast<size_t>(i)] = apvts.getRawParameterValue(kKnobIds[i]);
        ccKnobs_[static_cast<size_t>(i)] = midiCc_.findEntry(kKnobIds[i]);
    }

    userBanksRoot_ = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
                         .getChildFile("Alan Marcero")
                         .getChildFile("OpenAM-AN1x")
                         .getChildFile("UserBanks");
    if (wrapperType != wrapperType_Undefined) {
        extSettings_.loadDefaults("OpenAM-AN1x");
        patchManager_.loadDatabase();
    }
    rtSettings_.publish(extSettings_.rt);

    autoDiscoverAndLoadRom();
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        refreshSnapshotLocked();
    }

    lastSavedBlock_ = capturePatchStateBlock();
    abSlots_.captureCurrentIntoActive(lastSavedBlock_);
    undo_.reset(lastSavedBlock_);
    rebuildPatchManagerBanks();
    lastSession_.initialize();
    if (juce::MessageManager::getInstanceWithoutCreating() != nullptr)
        startTimerHz(5);
}

OpenAN1xProcessor::~OpenAN1xProcessor() {
    stopTimer();
    lastSession_.shutdown();
    MultiBoardPool* retiring = nullptr;
    {
        std::lock_guard<std::mutex> poolLock(gPoolLifecycleMutex);
        --gPoolRefCount;
        if (gPoolRefCount == 0 && gMultiBoardPool != nullptr) {
            retiring = gMultiBoardPool;
            gMultiBoardPool = nullptr;
            retiring->stopping.store(true, std::memory_order_release);
        }
    }
    if (retiring != nullptr) {
        {
            std::lock_guard<std::mutex> lk(retiring->wakeMutex);
        }
        retiring->wakeCv.notify_all();
        std::for_each(retiring->workers.begin(), retiring->workers.end(), [](std::thread& t) {
            if (t.joinable())
                t.join();
        });
        delete retiring;
    }
}

void OpenAN1xProcessor::timerCallback() {
    uint64_t h = 14695981039346656037ULL;
    auto mix = [&](uint32_t v) {
        h ^= static_cast<uint64_t>(v);
        h *= 1099511628211ULL;
    };
    auto mixF = [&](float f) {
        uint32_t bits = 0;
        std::memcpy(&bits, &f, sizeof(bits));
        mix(bits);
    };
    mixF(MidiCcMapping::valueForEntry(ccMasterGain_));
    mixF(MidiCcMapping::valueForEntry(ccFxEnabled_));
    mixF(MidiCcMapping::valueForEntry(ccUnisonOn_));
    mixF(MidiCcMapping::valueForEntry(ccUnisonModel_));
    mixF(MidiCcMapping::valueForEntry(ccUnisonVoices_));
    mixF(MidiCcMapping::valueForEntry(ccUnisonDetune_));
    mixF(MidiCcMapping::valueForEntry(ccUnisonSpread_));
    mixF(MidiCcMapping::valueForEntry(ccUnisonBody_));
    mixF(MidiCcMapping::valueForEntry(ccUnisonVintage_));
    for (int i = 0; i < 8; ++i)
        mixF(MidiCcMapping::valueForEntry(ccKnobs_[static_cast<size_t>(i)]));
    const auto snap = getUiSnapshot();
    mix(static_cast<uint32_t>(snap.currentVoice));
    mix(static_cast<uint32_t>(snap.editRotaryPos));
    mix(snap.ledScene1 ? 1u : 0u);
    mix(snap.ledScene2 ? 1u : 0u);
    mix(static_cast<uint32_t>(snap.variType));
    mix(static_cast<uint32_t>(snap.variWet));
    mix(static_cast<uint32_t>(snap.delayLvl));
    mix(static_cast<uint32_t>(snap.revLvl));
    for (char c : snap.lcdText) mix(static_cast<uint8_t>(c));
    if (h == lastUndoHash_)
        return;
    const auto blk = capturePatchStateBlock(true);
    if (blk.getSize() > 0) {
        lastUndoHash_ = h;
        undo_.pushSnapshot(blk, "panel");
    }
}

bool OpenAN1xProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    return layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

void OpenAN1xProcessor::prepareToPlay(double sampleRate, int samplesPerBlock) {
    int latency = 0;
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        sampleRate_ = std::max(8000.0, sampleRate);
        board_.setHostSampleRate(sampleRate_);
        std::for_each(extraBoards_.begin(), extraBoards_.end(), [this](auto& b) {
            if (b) b->setHostSampleRate(sampleRate_);
        });
        const size_t expBufLen = static_cast<size_t>(std::max(4096, samplesPerBlock));
        std::for_each(expBufL_.begin(), expBufL_.end(), [expBufLen](auto& buf) { buf.assign(expBufLen, 0.0f); });
        std::for_each(expBufR_.begin(), expBufR_.end(), [expBufLen](auto& buf) { buf.assign(expBufLen, 0.0f); });
        analogUnison_.prepare(sampleRate_);
        safetyLimiter_.prepare(sampleRate_);
        const auto mode = suite::SafetyLimiter::effectiveMode(extSettings_.rt.limiterMode, extSettings_.rt.zeroLatencyMode);
        safetyLimiter_.setMode(mode);
        latency = suite::SafetyLimiter::latencyForMode(mode);
        midiOutFramer_.reset();
        midiClockPhase_ = 0.0;
        hostWasPlaying_ = false;
        deferredMidi_.ensureSize(4096);
    }
    setLatencySamples(latency);
}

void OpenAN1xProcessor::releaseResources() {
    std::lock_guard<std::mutex> lock(boardMutex_);
    analogUnison_.reset();
    safetyLimiter_.reset();
}

uint64_t OpenAN1xProcessor::getExtraBoardRenderedSamples(int extraIdx) const noexcept {
    if (extraIdx < 0 || extraIdx >= kExtraBoards) return 0;
    std::lock_guard<std::mutex> lock(boardMutex_);
    return extraState_[static_cast<size_t>(extraIdx)].renderedSamples;
}

void OpenAN1xProcessor::syncExtraBoardsFromPrimaryLocked() {
    voiceRouter_.clearAll();
    activeNotesChLo_.fill(0);
    activeNotesChHi_.fill(0);
    if (!expandedPoly_.load(std::memory_order_relaxed) || !board_.isRomLoaded()) {
        std::for_each(extraState_.begin(), extraState_.end(), [](ExtraBoardState& st) noexcept {
            st.syncSamples = 0;
            st.tailSamples = 0;
        });
        return;
    }

    size_t idx = 0;
    std::for_each(extraBoards_.begin(), extraBoards_.end(), [&](auto& b) {
        if (!b) b = std::make_unique<openan1x::AN1xBoard>();
        b->cloneFrom(board_);
        extraState_[idx].syncSamples = 0;
        extraState_[idx].tailSamples = 0;
        ++idx;
    });
}

void OpenAN1xProcessor::mirrorEditBufferToExtrasLocked() {
    const auto eb = board_.captureEditBuffer();
    std::for_each(extraBoards_.begin(), extraBoards_.end(), [&eb](auto& b) {
        if (b && b->isRomLoaded()) b->restoreEditBuffer(eb);
    });
    markExtraSyncLocked(60.0);
}

void OpenAN1xProcessor::markExtraSyncLocked(double ms) noexcept {
    const int needed = std::max(1, static_cast<int>(std::lround(ms * sampleRate_ * 0.001)));
    size_t idx = 0;
    std::for_each(extraBoards_.begin(), extraBoards_.end(), [&](const auto& b) noexcept {
        if (b && b->isRomLoaded() && extraState_[idx].syncSamples < needed)
            extraState_[idx].syncSamples = needed;
        ++idx;
    });
}

void OpenAN1xProcessor::broadcastMidiToExtrasLocked(const uint8_t* data, size_t len, double syncMs) {
    if (data == nullptr || len == 0) return;
    std::for_each(extraBoards_.begin(), extraBoards_.end(), [data, len](auto& b) {
        if (b && b->isRomLoaded()) b->sendMidiMessage(data, len);
    });
    markExtraSyncLocked(syncMs);
}

void OpenAN1xProcessor::routeNoteLocked(const uint8_t raw[3], int note, uint8_t vel, bool isNoteOn) {
    const int ch = static_cast<int>(raw[0] & 0x0Fu);
    const size_t chIdx = static_cast<size_t>(ch);
    const int n7 = note & 0x7F;
    const uint8_t msg[3] = { raw[0], static_cast<uint8_t>(n7), vel };

    if (!isNoteOn) {
        if (n7 < 64) activeNotesChLo_[chIdx] &= ~(1ULL << n7);
        if (n7 >= 64) activeNotesChHi_[chIdx] &= ~(1ULL << (n7 - 64));
        const int owner = voiceRouter_.routeNoteOff(ch, n7);
        if (owner > 0 && owner < kNumBoards) {
            const size_t eIdx = static_cast<size_t>(owner - 1);
            if (extraBoards_[eIdx] && extraBoards_[eIdx]->isRomLoaded()) {
                extraBoards_[eIdx]->sendMidiMessage(msg, 3);
                const int minSync = std::max(1, static_cast<int>(std::lround(40.0 * sampleRate_ * 0.001)));
                extraState_[eIdx].syncSamples = std::max(extraState_[eIdx].syncSamples, minSync);
                return;
            }
        }
        board_.sendMidiMessage(msg, 3);
        return;
    }

    if (n7 < 64) activeNotesChLo_[chIdx] |= (1ULL << n7);
    if (n7 >= 64) activeNotesChHi_[chIdx] |= (1ULL << (n7 - 64));

    const bool extrasReady = expandedPoly_.load(std::memory_order_relaxed)
                             && std::all_of(extraBoards_.begin(), extraBoards_.end(), [](const auto& b) noexcept {
                                    return b != nullptr && b->isRomLoaded();
                                });
    const bool primaryOnly = board_.noteRequiresPrimaryBoard(n7);
    const auto route = voiceRouter_.allocateNoteOn(ch, n7, extrasReady, primaryOnly);

    if (route.releaseBoard > 0 && route.releaseBoard < kNumBoards) {
        const size_t relIdx = static_cast<size_t>(route.releaseBoard - 1);
        if (extraBoards_[relIdx] && extraBoards_[relIdx]->isRomLoaded()) {
            const uint8_t relOff[3] = { static_cast<uint8_t>(0x80u | ch), static_cast<uint8_t>(n7), 0u };
            extraBoards_[relIdx]->sendMidiMessage(relOff, 3);
            const int minSync = std::max(1, static_cast<int>(std::lround(40.0 * sampleRate_ * 0.001)));
            extraState_[relIdx].syncSamples = std::max(extraState_[relIdx].syncSamples, minSync);
        }
    }

    if (route.board > 0 && route.board < kNumBoards) {
        const size_t eIdx = static_cast<size_t>(route.board - 1);
        if (extraBoards_[eIdx] && extraBoards_[eIdx]->isRomLoaded()) {
            extraBoards_[eIdx]->sendMidiMessage(msg, 3);
            const double holdMs = extraBoards_[eIdx]->hasFxTailEnabled() ? 1600.0 : 600.0;
            const int holdSamples = std::max(1, static_cast<int>(std::lround(holdMs * sampleRate_ * 0.001)));
            const int minSync = std::max(1, static_cast<int>(std::lround(40.0 * sampleRate_ * 0.001)));
            extraState_[eIdx].tailSamples = std::max(extraState_[eIdx].tailSamples, holdSamples);
            extraState_[eIdx].syncSamples = std::max(extraState_[eIdx].syncSamples, minSync);
            return;
        }
    }

    board_.sendMidiMessage(msg, 3);
}

void OpenAN1xProcessor::releaseTrackedNotesLocked(int channelFilter) {
    const int chStart = (channelFilter >= 0 && channelFilter < 16) ? channelFilter : 0;
    const int chEnd   = (channelFilter >= 0 && channelFilter < 16) ? channelFilter : 15;
    std::array<int, 16> chList{};
    std::iota(chList.begin(), chList.end(), 0);
    std::for_each(chList.begin() + chStart, chList.begin() + chEnd + 1, [&](int ch) {
        const auto idx = static_cast<size_t>(ch);
        const uint64_t lo = activeNotesChLo_[idx];
        const uint64_t hi = activeNotesChHi_[idx];
        activeNotesChLo_[idx] = 0;
        activeNotesChHi_[idx] = 0;
        if (channelFilter < 0 && lo == 0 && hi == 0 && ch != 0 && !voiceRouter_.isSustainDown(ch)) {
            voiceRouter_.clearChannel(ch);
            return;
        }
        const uint8_t susOff[3] = { static_cast<uint8_t>(0xB0u | ch), 64u, 0u };
        board_.sendMidiMessage(susOff, 3);
        broadcastMidiToExtrasLocked(susOff, 3, 40.0);

        auto sendNoteOffToOwner = [&](int note) {
            const uint8_t off[3] = { static_cast<uint8_t>(0x80u | ch), static_cast<uint8_t>(note), 0u };
            const int owner = voiceRouter_.noteOwner(ch, note);
            if (owner > 0 && owner < kNumBoards) {
                const size_t eIdx = static_cast<size_t>(owner - 1);
                if (extraBoards_[eIdx] && extraBoards_[eIdx]->isRomLoaded()) {
                    extraBoards_[eIdx]->sendMidiMessage(off, 3);
                    const int minSync = std::max(1, static_cast<int>(std::lround(40.0 * sampleRate_ * 0.001)));
                    extraState_[eIdx].syncSamples = std::max(extraState_[eIdx].syncSamples, minSync);
                    return;
                }
            }
            board_.sendMidiMessage(off, 3);
        };

        std::array<int, 64> bitIdx{};
        std::iota(bitIdx.begin(), bitIdx.end(), 0);
        std::for_each(bitIdx.begin(), bitIdx.end(), [&](int n) {
            if ((lo >> n) & 1ULL) sendNoteOffToOwner(n);
            if ((hi >> n) & 1ULL) sendNoteOffToOwner(n + 64);
        });
        voiceRouter_.clearChannel(ch);
    });
}

void OpenAN1xProcessor::reset() {
    std::lock_guard<std::mutex> lock(boardMutex_);
    uint16_t activeMask = 1u; // always include channel 0 without overflowing the 256-byte SCI1 RX FIFO
    std::array<int, 16> chList{};
    std::iota(chList.begin(), chList.end(), 0);
    std::for_each(chList.begin(), chList.end(), [&](int ch) {
        const size_t idx = static_cast<size_t>(ch);
        if ((activeNotesChLo_[idx] | activeNotesChHi_[idx]) != 0 || voiceRouter_.isSustainDown(ch))
            activeMask |= static_cast<uint16_t>(1u << ch);
    });
    releaseTrackedNotesLocked(-1);
    std::for_each(chList.begin(), chList.end(), [&](int ch) {
        if ((activeMask & (1u << ch)) == 0) return;
        const uint8_t ano[3] = { static_cast<uint8_t>(0xB0u | ch), 123u, 0u };
        const uint8_t aso[3] = { static_cast<uint8_t>(0xB0u | ch), 120u, 0u };
        board_.sendMidiMessage(ano, 3);
        board_.sendMidiMessage(aso, 3);
        broadcastMidiToExtrasLocked(ano, 3, 40.0);
        broadcastMidiToExtrasLocked(aso, 3, 40.0);
    });
    board_.getMdspMutable().clearAudioState();
    size_t eIdx = 0;
    std::for_each(extraBoards_.begin(), extraBoards_.end(), [&](auto& b) {
        if (b) b->getMdspMutable().clearAudioState();
        extraState_[eIdx].tailSamples = 0;
        ++eIdx;
    });
    midiOutFramer_.reset();
    analogUnison_.reset();
    safetyLimiter_.reset();
}

void OpenAN1xProcessor::enqueueCmd(const UiCmd& cmd) noexcept {
    (void)uiCmdFifo_.push(cmd);
}

void OpenAN1xProcessor::drainUiCommandsLocked() {
    UiCmd cmd;
    while (uiCmdFifo_.pop(cmd)) {
        switch (cmd.type) {
            case UiCmd::Type::Knob: {
                const int k = std::clamp(cmd.i1, 0, 7);
                lastKnobSent_[static_cast<size_t>(k)] = cmd.f1;
                board_.setKnob(k, cmd.f1);
                std::for_each(extraBoards_.begin(), extraBoards_.end(), [k, v = cmd.f1](auto& b) {
                    if (b && b->isRomLoaded()) b->setKnob(k, v);
                });
                markExtraSyncLocked(80.0);
                break;
            }
            case UiCmd::Type::PitchBend: {
                pitchBendUi_ = cmd.f1;
                board_.setPitchBend(cmd.f1);
                const int val14 = std::clamp(int(std::lround((cmd.f1 * 0.5f + 0.5f) * 16383.0f)), 0, 16383);
                const uint8_t pb[3] = { 0xE0, uint8_t(val14 & 0x7F), uint8_t((val14 >> 7) & 0x7F) };
                board_.sendMidiMessage(pb, 3);
                std::for_each(extraBoards_.begin(), extraBoards_.end(), [v = cmd.f1](auto& b) {
                    if (b && b->isRomLoaded()) b->setPitchBend(v);
                });
                broadcastMidiToExtrasLocked(pb, 3, 40.0);
                break;
            }
            case UiCmd::Type::ModWheel: {
                modWheelUi_ = cmd.f1;
                lastModWheelSent_ = cmd.f1;
                board_.setModWheel(cmd.f1);
                const uint8_t ccVal = uint8_t(std::clamp(int(std::lround(cmd.f1 * 127.0f)), 0, 127));
                const uint8_t mw[3] = { 0xB0, 1, ccVal };
                board_.sendMidiMessage(mw, 3);
                std::for_each(extraBoards_.begin(), extraBoards_.end(), [v = cmd.f1](auto& b) {
                    if (b && b->isRomLoaded()) b->setModWheel(v);
                });
                broadcastMidiToExtrasLocked(mw, 3, 80.0);
                break;
            }
            case UiCmd::Type::Ribbon:
                ribbonXUi_ = cmd.f1;
                ribbonZUi_ = cmd.f2;
                ribbonTouchedUi_ = (cmd.i1 != 0);
                lastRibbonXSent_ = cmd.f1;
                lastRibbonZSent_ = cmd.f2;
                board_.setRibbon(cmd.f1, cmd.f2, cmd.i1 != 0);
                std::for_each(extraBoards_.begin(), extraBoards_.end(), [x = cmd.f1, z = cmd.f2, t = (cmd.i1 != 0)](auto& b) {
                    if (b && b->isRomLoaded()) b->setRibbon(x, z, t);
                });
                markExtraSyncLocked(80.0);
                break;
            case UiCmd::Type::VirtualMidi:
                if (cmd.midiLen > 0) {
                    if (cmd.midiLen >= 3) {
                        const uint8_t st = cmd.midiBytes[0] & 0xF0u;
                        const int n = cmd.midiBytes[1] & 0x7F;
                        if (st == 0x90u && cmd.midiBytes[2] > 0) {
                            routeNoteLocked(cmd.midiBytes, n, cmd.midiBytes[2], true);
                            break;
                        }
                        if (st == 0x80u || (st == 0x90u && cmd.midiBytes[2] == 0)) {
                            routeNoteLocked(cmd.midiBytes, n, cmd.midiBytes[2], false);
                            break;
                        }
                    }
                    board_.sendMidiMessage(cmd.midiBytes, cmd.midiLen);
                    broadcastMidiToExtrasLocked(cmd.midiBytes, cmd.midiLen, 40.0);
                }
                break;
            case UiCmd::Type::Panic: {
                uint16_t activeMask = 1u;
                std::array<int, 16> chList{};
                std::iota(chList.begin(), chList.end(), 0);
                std::for_each(chList.begin(), chList.end(), [&](int ch) {
                    const size_t idx = static_cast<size_t>(ch);
                    if ((activeNotesChLo_[idx] | activeNotesChHi_[idx]) != 0 || voiceRouter_.isSustainDown(ch))
                        activeMask |= static_cast<uint16_t>(1u << ch);
                });
                releaseTrackedNotesLocked(-1);
                std::for_each(chList.begin(), chList.end(), [&](int ch) {
                    if ((activeMask & (1u << ch)) == 0) return;
                    const uint8_t ano[3] = { static_cast<uint8_t>(0xB0u | ch), 123u, 0u };
                    const uint8_t aso[3] = { static_cast<uint8_t>(0xB0u | ch), 120u, 0u };
                    board_.sendMidiMessage(ano, 3);
                    board_.sendMidiMessage(aso, 3);
                    broadcastMidiToExtrasLocked(ano, 3, 40.0);
                    broadcastMidiToExtrasLocked(aso, 3, 40.0);
                });
                analogUnison_.reset();
                safetyLimiter_.reset();
                setToastLocked("All Notes Off");
                break;
            }
        }
    }
}

void OpenAN1xProcessor::emitMidiClockIfNeededLocked(int numSamples, double bpm, bool playing) {
    if (playing && !hostWasPlaying_) {
        board_.sendMidiByte(0xFA);
        midiClockPhase_ = 0.0;
    } else if (!playing && hostWasPlaying_) {
        board_.sendMidiByte(0xFC);
    }
    hostWasPlaying_ = playing;
    if (!playing) return;

    const double safeBpm = std::clamp(std::isfinite(bpm) ? bpm : 120.0, 20.0, 300.0);
    const double clocksPerSample = (safeBpm * 24.0) / (60.0 * sampleRate_);
    midiClockPhase_ += clocksPerSample * static_cast<double>(numSamples);
    while (midiClockPhase_ >= 1.0) {
        board_.sendMidiByte(0xF8);
        midiClockPhase_ -= 1.0;
    }
}

void OpenAN1xProcessor::processBlockBypassed(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) {
    buffer.clear();
    if (bypassReleaseQueued_) return;

    // The board does not get the note-offs or pedal-ups of a bypassed block. Release on resume.
    deferredMidi_.clear();
    for (int ch = 1; ch <= 16; ++ch) {
        deferredMidi_.addEvent(juce::MidiMessage::controllerEvent(ch, 64, 0), 0);
        deferredMidi_.addEvent(juce::MidiMessage::allNotesOff(ch), 0);
    }
    bypassReleaseQueued_ = true;
}

void OpenAN1xProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) {
    juce::ScopedNoDenormals noDenormals;
    const auto t0 = std::chrono::steady_clock::now();
    buffer.clear();
    bypassReleaseQueued_ = false;

    const int numSamples = buffer.getNumSamples();
    if (numSamples <= 0 || buffer.getNumChannels() <= 0) return;

    keyboardState.processNextMidiBuffer(midiMessages, 0, numSamples, true);

    float* outL = buffer.getWritePointer(0);
    float* outR = (buffer.getNumChannels() > 1) ? buffer.getWritePointer(1) : outL;

    std::unique_lock<std::mutex> lock(boardMutex_, std::try_to_lock);
    int spinTry = 0;
    while (!lock.owns_lock() && spinTry < 8) {
        int pauseStep = 0;
        while (pauseStep < 64) {
            OPENAM_CPU_PAUSE();
            ++pauseStep;
        }
        (void)lock.try_lock();
        ++spinTry;
    }
    if (!lock.owns_lock()) {
        // Another thread holds the board lock. Keep this MIDI for the next block so no note-off is lost.
        for (const auto metadata : midiMessages)
            deferredMidi_.addEvent(metadata.data, metadata.numBytes, 0);
        midiMessages.clear();
        return;
    }
    if (!deferredMidi_.isEmpty()) {
        deferredMidi_.addEvents(midiMessages, 0, -1, 0);
        midiMessages.swapWith(deferredMidi_);
        deferredMidi_.clear();
    }

    const auto rt = rtSettings_.read();
    drainUiCommandsLocked();

    auto syncMappedParamsLocked = [&]() {
        const float masterGain = MidiCcMapping::valueForEntry(ccMasterGain_);
        const bool  fxEnabled  = MidiCcMapping::valueForEntry(ccFxEnabled_) > 0.5f;
        board_.setMasterGain(masterGain);
        board_.setEffectsEnabled(fxEnabled);
        std::for_each(extraBoards_.begin(), extraBoards_.end(), [masterGain, fxEnabled](auto& b) {
            if (!b) return;
            b->setMasterGain(masterGain);
            b->setEffectsEnabled(fxEnabled);
        });

        // Zero-allocation APVTS knob + performance sync (O(1) MidiCc entry reads)
        bool knobChanged = false;
        std::array<int, 8> knobIndices{};
        std::iota(knobIndices.begin(), knobIndices.end(), 0);
        std::for_each(knobIndices.begin(), knobIndices.end(), [&](int i) {
            const float v = MidiCcMapping::valueForEntry(ccKnobs_[static_cast<size_t>(i)]);
            if (std::fabs(v - lastKnobSent_[static_cast<size_t>(i)]) <= 0.002f) return;
            lastKnobSent_[static_cast<size_t>(i)] = v;
            board_.setKnob(i, v);
            std::for_each(extraBoards_.begin(), extraBoards_.end(), [i, v](auto& b) {
                if (b && b->isRomLoaded()) b->setKnob(i, v);
            });
            knobChanged = true;
        });
        if (knobChanged) markExtraSyncLocked(80.0);

        const float modV = MidiCcMapping::valueForEntry(ccModWheel_);
        if (std::fabs(modV - lastModWheelSent_) > 0.002f) {
            lastModWheelSent_ = modV;
            modWheelUi_ = modV;
            board_.setModWheel(modV);
            const uint8_t mw[3] = { 0xB0u, 1u, static_cast<uint8_t>(std::clamp(int(std::lround(modV * 127.0f)), 0, 127)) };
            board_.sendMidiMessage(mw, 3);
            std::for_each(extraBoards_.begin(), extraBoards_.end(), [modV](auto& b) {
                if (b && b->isRomLoaded()) b->setModWheel(modV);
            });
            broadcastMidiToExtrasLocked(mw, 3, 80.0);
        }
        const float ribX = MidiCcMapping::valueForEntry(ccRibbonX_);
        const float ribZ = MidiCcMapping::valueForEntry(ccRibbonZ_);
        if (std::fabs(ribX - lastRibbonXSent_) > 0.002f || std::fabs(ribZ - lastRibbonZSent_) > 0.002f) {
            lastRibbonXSent_ = ribX;
            lastRibbonZSent_ = ribZ;
            ribbonXUi_ = ribX;
            ribbonZUi_ = ribZ;
            ribbonTouchedUi_ = (ribZ > 0.01f);
            board_.setRibbon(ribX, ribZ, ribbonTouchedUi_);
            std::for_each(extraBoards_.begin(), extraBoards_.end(), [ribX, ribZ, t = ribbonTouchedUi_](auto& b) {
                if (b && b->isRomLoaded()) b->setRibbon(ribX, ribZ, t);
            });
            markExtraSyncLocked(80.0);
        }
    };
    syncMappedParamsLocked();

    double hostBpm = 120.0;
    bool hostPlaying = false;
    if (auto* ph = getPlayHead()) {
        if (const auto pos = ph->getPosition()) {
            if (const auto bpm = pos->getBpm()) hostBpm = *bpm;
            hostPlaying = pos->getIsPlaying();
        }
    }
    emitMidiClockIfNeededLocked(numSamples, hostBpm, hostPlaying);

    std::array<bool, kExtraBoards> extraStepped{};
    const int scratchCap = static_cast<int>(expBufL_[0].size());

    auto renderChunk = [&](int offset, int count) {
        int remaining = count;
        int pos = offset;
        while (remaining > 0) {
            const int slice = (scratchCap > 0) ? std::min(remaining, scratchCap) : remaining;
            std::array<bool, kExtraBoards> shouldStep{};
            std::array<int, kExtraBoards> heldCounts{};
            int activeExtraCount = 0;
            if (scratchCap > 0) {
                size_t checkIdx = 0;
                while (checkIdx < kExtraBoards) {
                    auto& b = extraBoards_[checkIdx];
                    if (b && b->isRomLoaded()) {
                        const int held = voiceRouter_.boardActiveNotes(static_cast<int>(checkIdx + 1));
                        heldCounts[checkIdx] = held;
                        shouldStep[checkIdx] = held > 0
                                            || b->hasPendingMidiRx()
                                            || extraState_[checkIdx].syncSamples > 0
                                            || extraState_[checkIdx].tailSamples > 0;
                        if (shouldStep[checkIdx])
                            ++activeExtraCount;
                    }
                    ++checkIdx;
                }
            }

            if (activeExtraCount > 0 && gMultiBoardPool != nullptr) {
                MultiBoardPool& pool = *gMultiBoardPool;
                std::atomic<int> pendingJobs{ activeExtraCount };
                std::array<ExtraBoardJobCtx, kExtraBoards> jobCtxs{};
                std::array<BoardRenderJob, kExtraBoards> jobs{};
                int pushed = 0;
                while (pool.queueLock.exchange(1u, std::memory_order_acquire) != 0u)
                    OPENAM_CPU_PAUSE();
                size_t qIdx = 0;
                while (qIdx < kExtraBoards) {
                    if (shouldStep[qIdx]) {
                        jobCtxs[qIdx] = { extraBoards_[qIdx].get(), expBufL_[qIdx].data(), expBufR_[qIdx].data(), slice };
                        jobs[qIdx] = { &runExtraBoardJob, &jobCtxs[qIdx], &pendingJobs };
                        if (static_cast<size_t>(pool.queuedCount.load(std::memory_order_relaxed)) < MultiBoardPool::kQueueCap) {
                            pool.queue[pool.tail] = &jobs[qIdx];
                            pool.tail = (pool.tail + 1u) % MultiBoardPool::kQueueCap;
                            ++pushed;
                        }
                    }
                    ++qIdx;
                }
                if (pushed > 0)
                    pool.queuedCount.fetch_add(pushed, std::memory_order_seq_cst);
                pool.queueLock.store(0u, std::memory_order_release);
                if (pushed < activeExtraCount)
                    pendingJobs.fetch_sub(activeExtraCount - pushed, std::memory_order_acq_rel);
                if (pushed > 0 && pool.sleepingWorkers.load(std::memory_order_seq_cst) > 0) {
                    {
                        std::lock_guard<std::mutex> lk(pool.wakeMutex);
                    }
                    pool.wakeCv.notify_all();
                }

                board_.renderAudio(outL + pos, outR + pos, slice);

                while (pendingJobs.load(std::memory_order_acquire) > 0) {
                    if (!popAndRunBoardJob(pool))
                        OPENAM_CPU_PAUSE();
                }
                if (pushed < activeExtraCount) {
                    size_t fbIdx = 0;
                    int skipped = 0;
                    while (fbIdx < kExtraBoards) {
                        if (shouldStep[fbIdx]) {
                            ++skipped;
                            if (skipped > pushed)
                                extraBoards_[fbIdx]->renderAudio(expBufL_[fbIdx].data(), expBufR_[fbIdx].data(), slice);
                        }
                        ++fbIdx;
                    }
                }
            }
            if (activeExtraCount == 0 || gMultiBoardPool == nullptr) {
                board_.renderAudio(outL + pos, outR + pos, slice);
                if (activeExtraCount > 0) {
                    size_t serIdx = 0;
                    while (serIdx < kExtraBoards) {
                        if (shouldStep[serIdx])
                            extraBoards_[serIdx]->renderAudio(expBufL_[serIdx].data(), expBufR_[serIdx].data(), slice);
                        ++serIdx;
                    }
                }
            }

            if (activeExtraCount > 0) {
                size_t eIdx = 0;
                std::for_each(extraBoards_.begin(), extraBoards_.end(), [&](auto& b) {
                    const size_t idx = eIdx++;
                    if (!shouldStep[idx]) return;

                    extraStepped[idx] = true;
                    extraState_[idx].renderedSamples += static_cast<uint64_t>(slice);

                    float chunkPeak = 0.0f;
                    float* dstL = outL + pos;
                    float* dstR = outR + pos;
                    std::transform(dstL, dstL + slice, expBufL_[idx].begin(), dstL, [&chunkPeak](float a, float v) noexcept {
                        chunkPeak = std::max(chunkPeak, std::fabs(v));
                        return a + v;
                    });
                    std::transform(dstR, dstR + slice, expBufR_[idx].begin(), dstR, [&chunkPeak](float a, float v) noexcept {
                        chunkPeak = std::max(chunkPeak, std::fabs(v));
                        return a + v;
                    });

                    extraState_[idx].syncSamples = std::max(0, extraState_[idx].syncSamples - slice);

                    std::array<int, 10> vIdx{};
                    std::iota(vIdx.begin(), vIdx.end(), 0);
                    const bool voiceActive = std::any_of(vIdx.begin(), vIdx.end(), [&b](int v) noexcept {
                        return b->getVoiceLevel(v) > 1.0e-4f;
                    });
                    if (heldCounts[idx] > 0 || voiceActive) {
                        const double holdMs = b->hasFxTailEnabled() ? 1600.0 : 400.0;
                        const int holdSamples = std::max(1, static_cast<int>(std::lround(holdMs * sampleRate_ * 0.001)));
                        extraState_[idx].tailSamples = std::max(extraState_[idx].tailSamples, holdSamples);
                        return;
                    }
                    const int nextTail = std::max(0, extraState_[idx].tailSamples - slice);
                    if (chunkPeak > 1.0e-5f) {
                        const int decayHold = std::max(1, static_cast<int>(std::lround(0.064 * sampleRate_)));
                        extraState_[idx].tailSamples = std::max(nextTail, decayHold);
                        return;
                    }
                    extraState_[idx].tailSamples = nextTail;
                });
            }

            pos += slice;
            remaining -= slice;
        }
    };

    auto dispatchMidi = [&](const juce::MidiMessage& msg) {
        const uint8_t* raw = msg.getRawData();
        const int sz = msg.getRawDataSize();
        if (sz <= 0) return;
        if (msg.isSysEx()) {
            board_.sendMidiMessage(raw, static_cast<size_t>(sz));
            broadcastMidiToExtrasLocked(raw, static_cast<size_t>(sz), static_cast<double>(sz) * 0.35 + 150.0);
            return;
        }
        if (rt.midiChannelFilter > 0 && msg.getChannel() != rt.midiChannelFilter)
            return;

        if (msg.isController()) {
            const int cc = msg.getControllerNumber();
            const int val = msg.getControllerValue();
            if (cc == 120 || cc == 123) {
                releaseTrackedNotesLocked(static_cast<int>(raw[0] & 0x0Fu));
                board_.sendMidiMessage(raw, static_cast<size_t>(sz));
                broadcastMidiToExtrasLocked(raw, static_cast<size_t>(sz), 40.0);
                if (cc == 120) {
                    analogUnison_.reset();
                    safetyLimiter_.reset();
                }
                return;
            }
            if (cc == 121) {
                pitchBendUi_ = 0.0f;
                modWheelUi_ = 0.0f;
                ribbonZUi_ = 0.0f;
                ribbonTouchedUi_ = false;
                board_.setPitchBend(0.0f);
                board_.setModWheel(0.0f);
                std::for_each(extraBoards_.begin(), extraBoards_.end(), [](auto& b) {
                    if (!b || !b->isRomLoaded()) return;
                    b->setPitchBend(0.0f);
                    b->setModWheel(0.0f);
                });
                midiCc_.clearPerformance();
                board_.sendMidiMessage(raw, static_cast<size_t>(sz));
                broadcastMidiToExtrasLocked(raw, static_cast<size_t>(sz), 40.0);
                return;
            }
            if (cc < 120 && midiCc_.applyCc(cc, val)) {
                syncMappedParamsLocked();
                return;
            }
            if (cc == 64) {
                const int effectiveVal = rt.sustainInverted ? (127 - val) : val;
                voiceRouter_.setSustainPedal(static_cast<int>(raw[0] & 0x0Fu), effectiveVal >= 64);
                const uint8_t sus[3] = { raw[0], 64u, static_cast<uint8_t>(effectiveVal) };
                board_.sendMidiMessage(sus, 3);
                broadcastMidiToExtrasLocked(sus, 3, 40.0);
                return;
            }
            if (cc == 1) modWheelUi_ = static_cast<float>(val) / 127.0f;
            board_.sendMidiMessage(raw, static_cast<size_t>(sz));
            broadcastMidiToExtrasLocked(raw, static_cast<size_t>(sz), 40.0);
            return;
        }

        if (msg.isProgramChange()) {
            if (rt.ignoreProgramChange) return;
            midiCc_.clearPerformance();
            board_.sendMidiMessage(raw, static_cast<size_t>(sz));
            broadcastMidiToExtrasLocked(raw, static_cast<size_t>(sz), 420.0);
            return;
        }

        if (msg.isNoteOn()) {
            const int note = suite::applyScaleLock(msg.getNoteNumber(), rt.scaleLockRoot,
                                                   static_cast<suite::ScaleLockType>(rt.scaleLockType));
            const uint8_t vel = static_cast<uint8_t>(suite::shapeVelocity127(msg.getVelocity(), rt.velocityCurve));
            routeNoteLocked(raw, note, vel, true);
            return;
        }

        if (msg.isNoteOff()) {
            const int note = suite::applyScaleLock(msg.getNoteNumber(), rt.scaleLockRoot,
                                                   static_cast<suite::ScaleLockType>(rt.scaleLockType));
            routeNoteLocked(raw, note, raw[2], false);
            return;
        }

        if (msg.isChannelPressure()) {
            const uint8_t shaped = static_cast<uint8_t>(suite::shapeVelocity127(msg.getChannelPressureValue(), rt.aftertouchCurve));
            uint8_t atMsg[2] = { raw[0], shaped };
            board_.sendMidiMessage(atMsg, 2);
            broadcastMidiToExtrasLocked(atMsg, 2, 40.0);
            return;
        }

        if (msg.isPitchWheel()) {
            pitchBendUi_ = (static_cast<float>(msg.getPitchWheelValue()) - 8192.0f) / 8192.0f;
        }

        board_.sendMidiMessage(raw, static_cast<size_t>(sz));
        broadcastMidiToExtrasLocked(raw, static_cast<size_t>(sz), 40.0);
    };

    // Sample-accurate MIDI sub-block rendering
    int cursor = 0;
    for (const auto metadata : midiMessages) {
        const int evPos = std::clamp(metadata.samplePosition, cursor, numSamples);
        if (evPos > cursor) {
            renderChunk(cursor, evPos - cursor);
            cursor = evPos;
        }
        dispatchMidi(metadata.getMessage());
    }
    if (cursor < numSamples)
        renderChunk(cursor, numSamples - cursor);

    suite::AnalogUnisonEnsemble::Params uniP;
    uniP.enabled = MidiCcMapping::valueForEntry(ccUnisonOn_) > 0.5f;
    uniP.model = std::clamp(static_cast<int>(std::lround(MidiCcMapping::valueForEntry(ccUnisonModel_))), 0, 2);
    uniP.voices = std::clamp(static_cast<int>(std::lround(MidiCcMapping::valueForEntry(ccUnisonVoices_))), 2, 12);
    uniP.detuneCents = std::clamp(MidiCcMapping::valueForEntry(ccUnisonDetune_), 0.0f, 50.0f);
    uniP.spread = std::clamp(MidiCcMapping::valueForEntry(ccUnisonSpread_) * 0.01f, 0.0f, 1.0f);
    uniP.body = MidiCcMapping::valueForEntry(ccUnisonBody_) > 0.5f ? 1.0f : 0.0f;
    uniP.vintage = MidiCcMapping::valueForEntry(ccUnisonVintage_) > 0.5f ? 1.0f : 0.0f;
    analogUnison_.process(outL, outR, numSamples, uniP);

    // Master Volume + Safety Limiter
    safetyLimiter_.setMasterVolumeDb(rt.masterVolumeDb);
    safetyLimiter_.setMode(suite::SafetyLimiter::effectiveMode(rt.limiterMode, rt.zeroLatencyMode));
    safetyLimiter_.setCeilingDb(rt.limiterCeilingDb);
    safetyLimiter_.process(outL, outR, numSamples);

    // Standalone metronome & WAV recorder tap
    auto& bridge = suite::StandaloneAudioBridge::instance();
    bridge.mixMetronomeIfEnabled(outL, outR, numSamples, sampleRate_);
    const float* tapPtrs[2] = { outL, outR };
    bridge.tapAudioBlock(tapPtrs, 2, numSamples);

    // Zero-allocation streaming MIDI Out framing (fixes SysEx & non-SysEx drops!)
    midiMessages.clear();
    uint8_t txByte = 0;
    while (board_.popMidiOutByte(txByte))
        midiOutFramer_.pushByteToMidiBuffer(txByte, 0, midiMessages);

    board_.decayMeters();
    size_t decayIdx = 0;
    std::for_each(extraBoards_.begin(), extraBoards_.end(), [&](auto& b) {
        if (extraStepped[decayIdx] && b) b->decayMeters();
        ++decayIdx;
    });

    if (toastFramesRemaining_ > 0) {
        toastFramesRemaining_ = std::max(0, toastFramesRemaining_ - numSamples);
        if (toastFramesRemaining_ == 0) statusToastBuf_[0] = '\0';
    }

    const auto t1 = std::chrono::steady_clock::now();
    const double blockUs = (static_cast<double>(numSamples) / sampleRate_) * 1e6;
    const double spentUs = std::chrono::duration<double, std::micro>(t1 - t0).count();
    const float instantPct = (blockUs > 1.0) ? static_cast<float>(std::clamp(spentUs / blockUs * 100.0, 0.0, 100.0)) : 0.0f;
    lastCpuPct_ = 0.85f * lastCpuPct_ + 0.15f * instantPct;

    refreshSnapshotLocked();
}

int OpenAN1xProcessor::getCurrentProgram() {
    return currentProgramAtomic_.load(std::memory_order_relaxed);
}

void OpenAN1xProcessor::setCurrentProgram(int index) {
    const int idx = std::clamp(index, 0, 127);
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        if (!board_.isRomLoaded()) return;
        const bool wasBundled = bundledVoiceActive_;
        if (wasBundled) {
            // Firmware skips a redundant PC to the active slot; bounce off it to reload SRAM.
            if (board_.getCurrentVoiceNumber() == idx) sendProgramChange(board_, idx ^ 1);
            bundledVoiceActive_ = false;
        }
        const uint8_t pc[2] = { 0xC0, uint8_t(idx) };
        board_.sendMidiMessage(pc, 2);
        advanceOfflineMsLocked(380.0);

        const bool canCloneQuiet = voiceRouter_.totalActiveNotes() == 0
                                   && board_.getPeakL() < 1.0e-4f
                                   && board_.getPeakR() < 1.0e-4f;
        if (canCloneQuiet) {
            syncExtraBoardsFromPrimaryLocked();
        }
        if (!canCloneQuiet) {
            std::for_each(extraBoards_.begin(), extraBoards_.end(), [idx, wasBundled](auto& b) {
                if (!b || !b->isRomLoaded()) return;
                if (wasBundled && b->getCurrentVoiceNumber() == idx) sendProgramChange(*b, idx ^ 1);
                sendProgramChange(*b, idx);
            });
        }
        if (hwMidiLinkOut_) hwMidiLinkOut_->sendMessageNow(juce::MidiMessage::programChange(1, idx));
        refreshSnapshotLocked();
    }
    patchDirty_.store(false, std::memory_order_relaxed);
    updateHostDisplay(ChangeDetails().withProgramChanged(true).withNonParameterStateChanged(true));
    lastSession_.markDirty();
}

const juce::String OpenAN1xProcessor::getProgramName(int index) {
    const int idx = std::clamp(index, 0, 127);
    const auto cache = voiceNamesBuf_.read();
    if (!cache.romLoaded)
        return juce::String::formatted("%03d (No ROM)", idx + 1);
    // Not formatted("%s"): Windows _vsnwprintf reads a char* %s argument as UTF-16.
    return (juce::String::formatted("%03d ", idx + 1) + juce::String(cache.names[idx])).trimEnd();
}

std::vector<juce::String> OpenAN1xProcessor::getAllVoiceNames() const {
    std::lock_guard<std::mutex> lock(boardMutex_);
    std::vector<juce::String> names;
    names.reserve(128);
    for (int i = 0; i < 128; ++i) {
        if (board_.isRomLoaded())
            names.push_back((juce::String::formatted("%03d  ", i + 1) + juce::String(board_.getVoiceName(i))).trimEnd());
        else
            names.push_back(juce::String::formatted("%03d  ---", i + 1));
    }
    return names;
}

void OpenAN1xProcessor::getStateInformation(juce::MemoryBlock& destData) {
    std::vector<uint8_t> sramCopy(openan1x::AN1xBoard::kSramSize, 0u);
    std::array<uint8_t, openan1x::AN1xBoard::kEditBufSize> editBuf{};
    juce::String romPathCopy;
    int voiceCopy = 0;
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        const auto& sram = board_.getSram();
        const size_t copyBytes = std::min(sramCopy.size(), sram.size());
        if (copyBytes > 0)
            std::memcpy(sramCopy.data(), sram.data(), copyBytes);
        editBuf = board_.captureEditBuffer();
        romPathCopy = loadedRomPath_;
        voiceCopy = board_.getCurrentVoiceNumber();
    }

    juce::ValueTree root("OpenAN1xState");
    root.setProperty("version", 3, nullptr);
    root.addChild(apvts.copyState(), -1, nullptr);
    root.setProperty("sram", juce::Base64::toBase64(sramCopy.data(), sramCopy.size()), nullptr);
    root.setProperty("editBuf", juce::Base64::toBase64(editBuf.data(), editBuf.size()), nullptr);
    root.setProperty("romPath", romPathCopy, nullptr);
    root.setProperty("voice", voiceCopy, nullptr);
    root.setProperty("expandedPoly", expandedPoly_.load(std::memory_order_relaxed), nullptr);
    root.setProperty("editorWidth", savedEditorW_.load(std::memory_order_relaxed), nullptr);
    root.setProperty("editorHeight", savedEditorH_.load(std::memory_order_relaxed), nullptr);

    midiCc_.writeState(root);
    if (auto abXml = abSlots_.toXml())
        root.addChild(juce::ValueTree::fromXml(*abXml), -1, nullptr);
    if (auto extXml = extSettings_.toXml())
        root.addChild(juce::ValueTree::fromXml(*extXml), -1, nullptr);

    if (auto xml = root.createXml())
        copyXmlToBinary(*xml, destData);
}

void OpenAN1xProcessor::setStateInformation(const void* data, int sizeInBytes) {
    if (lastSession_.shouldIgnoreIncomingState()) return;
    auto xml = getXmlFromBinary(data, sizeInBytes);
    if (!xml) return;
    auto root = juce::ValueTree::fromXml(*xml);
    if (!root.isValid()) return;

    {
        auto suppress = lastSession_.suppressMarkingDirty();

        bool prevLock = false;
        float prevMasterDb = 0.0f;
        int prevLimiterMode = 0;
        float prevCeilingDb = -0.3f;
        {
            std::lock_guard<std::mutex> lock(boardMutex_);
            prevLock = extSettings_.rt.lockMasterSection;
            prevMasterDb = extSettings_.rt.masterVolumeDb;
            prevLimiterMode = extSettings_.rt.limiterMode;
            prevCeilingDb = extSettings_.rt.limiterCeilingDb;
        }
        auto* masterVolParam = apvts.getParameter("master_volume");
        const float prevMasterVolNorm = masterVolParam != nullptr ? masterVolParam->getValue() : 0.8f;

        auto paramsTree = root.getChildWithName(apvts.state.getType());
        if (paramsTree.isValid())
            apvts.replaceState(paramsTree);
        // replaceState keeps a raw bool value that snaps to the saved value. Snap it here.
        for (auto* param : getParameters())
            if (auto* boolParam = dynamic_cast<juce::AudioParameterBool*>(param))
                param->setValue(boolParam->get() ? 1.0f : 0.0f);
        if (prevLock && masterVolParam != nullptr)
            masterVolParam->setValueNotifyingHost(prevMasterVolNorm);

        const juce::String savedRom = root.getProperty("romPath").toString();
        const juce::String sramB64 = root.getProperty("sram").toString();
        bool needLoad = false;
        {
            std::lock_guard<std::mutex> lock(boardMutex_);
            needLoad = savedRom.isNotEmpty() && (!board_.isRomLoaded() || savedRom != loadedRomPath_);
        }
        if (needLoad) {
            juce::File f(savedRom);
            if (f.existsAsFile()) {
                juce::MemoryOutputStream sramCheck;
                const bool hasValidSram = sramB64.isNotEmpty()
                                          && juce::Base64::convertFromBase64(sramCheck, sramB64)
                                          && sramCheck.getDataSize() == openan1x::AN1xBoard::kSramSize;
                loadRomFromFile(f, false, !hasValidSram);
            }
        }

        const juce::String editB64 = root.getProperty("editBuf").toString();
        bool extRestored = false;
        int restoredLat = 0;
        {
            std::lock_guard<std::mutex> lock(boardMutex_);
            editRotaryPos_ = 0;
            bundledVoiceActive_ = false;

            if (sramB64.isNotEmpty()) {
                juce::MemoryOutputStream mos;
                if (juce::Base64::convertFromBase64(mos, sramB64)
                    && mos.getDataSize() == openan1x::AN1xBoard::kSramSize) {
                    board_.loadSram(static_cast<const uint8_t*>(mos.getData()), mos.getDataSize());
                    if (board_.isRomLoaded()) {
                        board_.reset(true);
                        board_.bootToReady(265000);
                        const int voice = int(root.getProperty("voice", 0));
                        if (voice >= 0 && voice < 128) {
                            const uint8_t pc[2] = { 0xC0, uint8_t(voice) };
                            board_.sendMidiMessage(pc, 2);
                            advanceOfflineMsLocked(350.0);
                        }
                    }
                }
            }

            // Restore live unsaved edit buffer AFTER boot/voice select so panel/Scene/FreeEG edits survive!
            if (editB64.isNotEmpty()) {
                juce::MemoryOutputStream emos;
                if (juce::Base64::convertFromBase64(emos, editB64)
                    && emos.getDataSize() == openan1x::AN1xBoard::kEditBufSize) {
                    std::array<uint8_t, openan1x::AN1xBoard::kEditBufSize> eb{};
                    std::memcpy(eb.data(), emos.getData(), eb.size());
                    board_.restoreEditBuffer(eb);
                }
            }

            midiCc_.restoreState(root);
            if (auto abTree = root.getChildWithName("OpenAMAbCompare"); abTree.isValid()) {
                if (auto abXml = abTree.createXml()) abSlots_.fromXml(abXml.get());
            }
            if (auto extTree = root.getChildWithName("OpenAMExtendedSettings"); extTree.isValid()) {
                if (auto extXml = extTree.createXml()) {
                    suite::ExtendedSettings restored;
                    restored.fromXml(extXml.get());
                    if (prevLock) {
                        restored.rt.lockMasterSection = true;
                        restored.rt.masterVolumeDb = prevMasterDb;
                        restored.rt.limiterMode = prevLimiterMode;
                        restored.rt.limiterCeilingDb = prevCeilingDb;
                    }
                    extSettings_ = restored;
                    rtSettings_.publish(extSettings_.rt);
                    const auto mode = suite::SafetyLimiter::effectiveMode(extSettings_.rt.limiterMode, extSettings_.rt.zeroLatencyMode);
                    safetyLimiter_.setMode(mode);
                    safetyLimiter_.setCeilingDb(extSettings_.rt.limiterCeilingDb);
                    safetyLimiter_.setMasterVolumeDb(extSettings_.rt.masterVolumeDb);
                    restoredLat = suite::SafetyLimiter::latencyForMode(mode);
                    extRestored = true;
                }
            }
            const int stateVersion = int(root.getProperty("version", 1));
            if (root.hasProperty("expandedPoly") && (stateVersion >= 3 || bool(root.getProperty("expandedPoly"))))
                expandedPoly_.store(bool(root.getProperty("expandedPoly")), std::memory_order_relaxed);
            if (root.hasProperty("editorWidth"))
                savedEditorW_.store(int(root.getProperty("editorWidth")), std::memory_order_relaxed);
            if (root.hasProperty("editorHeight"))
                savedEditorH_.store(int(root.getProperty("editorHeight")), std::memory_order_relaxed);

            syncExtraBoardsFromPrimaryLocked();
            refreshSnapshotLocked();
        }
        if (extRestored)
            setLatencySamples(restoredLat);
    }

    rebuildPatchManagerBanks();
    lastSavedBlock_ = capturePatchStateBlock();
    lastSession_.onExternalStateRestored();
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
        const uint32_t beVec = (uint32_t(data[0]) << 24) | (uint32_t(data[1]) << 16)
                             | (uint32_t(data[2]) << 8)  | uint32_t(data[3]);
        const uint32_t swVec = (uint32_t(data[1]) << 24) | (uint32_t(data[0]) << 16)
                             | (uint32_t(data[3]) << 8)  | uint32_t(data[2]);
        const bool okBe = (beVec >= 0x000100u && beVec < 0x004000u && (beVec & 1u) == 0);
        const bool okSw = (swVec >= 0x000100u && swVec < 0x004000u && (swVec & 1u) == 0);
        return okBe || okSw;
    };

    if (file.hasFileExtension(".zip")) {
        juce::ZipFile zip(file);
        for (int i = 0; i < zip.getNumEntries(); ++i) {
            auto* entry = zip.getEntry(i);
            if (!entry || entry->uncompressedSize != int64_t(openan1x::AN1xBoard::kRomSize)) continue;
            if (auto stream = std::unique_ptr<juce::InputStream>(zip.createStreamForEntry(i))) {
                std::vector<uint8_t> buf(openan1x::AN1xBoard::kRomSize);
                if (stream->read(buf.data(), int(buf.size())) == int(buf.size())
                    && isValidAn1xRom(buf.data(), buf.size())) {
                    outBytes = std::move(buf);
                    outName = entry->filename.fromLastOccurrenceOf("/", false, false);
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

bool OpenAN1xProcessor::loadRomFromFile(const juce::File& file, bool persistPath, bool seedDefaultBank) {
    std::vector<uint8_t> bytes;
    juce::String entryName;
    if (!tryLoadRomBytesFromFile(file, bytes, entryName)) {
        std::lock_guard<std::mutex> lock(boardMutex_);
        setToastLocked("Invalid ROM: need 1 MB AN1x .bin or .zip");
        refreshSnapshotLocked();
        return false;
    }

    const std::string sha = suite::sha256Hex(bytes.data(), bytes.size());
    const uint32_t crc = suite::crc32(bytes.data(), bytes.size());

    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        if (!board_.loadRom(bytes.data(), bytes.size())) return false;
        if (seedDefaultBank) seedBundledBankIntoBoard(board_);
        editRotaryPos_ = 0;
        bundledVoiceActive_ = false;
        loadedRomPath_ = file.getFullPathName();
        copyStr(loadedRomFilename_, file.getFileName().toRawUTF8());
        loadedRomSha256_ = sha;
        loadedRomCrc32_ = crc;
        if (persistPath) saveRomPathConfig(loadedRomPath_);
        board_.bootToReady(265000);
        syncExtraBoardsFromPrimaryLocked();
        if (persistPath) setToastLocked("Loaded AN1x ROM: " + entryName);
        refreshSnapshotLocked();
    }
    rebuildPatchManagerBanks();
    return true;
}

void OpenAN1xProcessor::autoDiscoverAndLoadRom() {
    auto cfg = getRomConfigFile();
    if (cfg.existsAsFile()) {
        juce::File saved(cfg.loadFileAsString().trim());
        if (saved.existsAsFile() && loadRomFromFile(saved, false)) return;
    }

    // Search subfolders only in the ROM folders. A recursive walk of a large Downloads folder took minutes.
    const std::pair<juce::File, bool> searchDirs[] = {
        { juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("OpenAM-AN1x").getChildFile("ROMs"), true },
        { juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("OpenAN1x").getChildFile("ROMs"), true },
        { juce::File::getSpecialLocation(juce::File::userHomeDirectory).getChildFile("Downloads"), false },
        { juce::File::getSpecialLocation(juce::File::currentExecutableFile).getParentDirectory(), false },
    };

    for (const auto& [dir, recursive] : searchDirs) {
        if (!dir.isDirectory()) continue;
        auto files = dir.findChildFiles(juce::File::findFiles, recursive, "*AN1x*.bin;*AN1X*.bin;*an1x*.bin;*AN1x*.zip;*AN1X*.zip;*an1x*.zip");
        std::stable_partition(files.begin(), files.end(), [](const juce::File& f) { return f.hasFileExtension("bin"); });
        for (const auto& f : files) {
            if (loadRomFromFile(f, false)) return;
        }
    }
}

void OpenAN1xProcessor::sendMidiChunkedLocked(const uint8_t* data, size_t len) {
    const bool mirrorLive = voiceRouter_.totalActiveNotes() > 0
                            || board_.getPeakL() >= 1.0e-4f
                            || board_.getPeakR() >= 1.0e-4f;
    const int chunkSteps = static_cast<int>(std::lround(50.0 * openan1x::AN1xBoard::kInternalSr * 0.001));
    size_t pos = 0;
    while (pos < len) {
        const size_t chunk = std::min<size_t>(128, len - pos);
        board_.sendMidiMessage(data + pos, chunk);
        advanceOfflineMsLocked(50.0); // 128 B at 31,250 bps takes 40.96 ms; keep 256 B SCI1 RX FIFO clear
        if (mirrorLive) {
            std::for_each(extraBoards_.begin(), extraBoards_.end(), [&](auto& b) {
                if (!b || !b->isRomLoaded()) return;
                b->sendMidiMessage(data + pos, chunk);
                float l = 0.0f;
                float r = 0.0f;
                int rem = chunkSteps;
                while (rem-- > 0) b->stepSample48k(l, r);
            });
        }
        pos += chunk;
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
        const bool mirrorLive = voiceRouter_.totalActiveNotes() > 0
                                || board_.getPeakL() >= 1.0e-4f
                                || board_.getPeakR() >= 1.0e-4f;
        sendMidiChunkedLocked(bytes, mb.getSize());
        advanceOfflineMsLocked(120.0);
        if (!mirrorLive) syncExtraBoardsFromPrimaryLocked();
        if (mirrorLive) markExtraSyncLocked(120.0);
        setToastLocked("Imported SysEx: " + file.getFileName());
        refreshSnapshotLocked();
    }
    rebuildPatchManagerBanks();
    updateHostDisplay(ChangeDetails().withNonParameterStateChanged(true));
    lastSession_.markDirty();
    return true;
}

bool OpenAN1xProcessor::loadAn1File(const juce::File& file) {
    juce::MemoryBlock mb;
    if (!file.existsAsFile() || !file.loadFileAsData(mb) || mb.getSize() < 64) return false;
    const auto* data = static_cast<const uint8_t*>(mb.getData());
    const size_t n = mb.getSize();

    // 1. Check for embedded AN1x SysEx blocks (F0 43 .. 5C .. F7) inside An1xEdit .an1 files
    std::vector<std::pair<size_t, size_t>> syxRanges;
    for (size_t i = 0; i + 6 < n; ++i) {
        if (data[i] == 0xF0 && data[i + 1] == 0x43 && (data[i + 3] == 0x5C || data[i + 2] == 0x00)) {
            for (size_t j = i + 4; j < n; ++j) {
                if (data[j] == 0xF7) {
                    syxRanges.emplace_back(i, j - i + 1);
                    i = j;
                    break;
                }
            }
        }
    }

    std::lock_guard<std::mutex> lock(boardMutex_);
    if (!syxRanges.empty()) {
        const bool mirrorLive = voiceRouter_.totalActiveNotes() > 0
                                || board_.getPeakL() >= 1.0e-4f
                                || board_.getPeakR() >= 1.0e-4f;
        std::for_each(syxRanges.begin(), syxRanges.end(), [&](const auto& range) {
            if (board_.isRomLoaded()) sendMidiChunkedLocked(data + range.first, range.second);
        });
        if (board_.isRomLoaded()) {
            advanceOfflineMsLocked(100.0);
            if (!mirrorLive) syncExtraBoardsFromPrimaryLocked();
            if (mirrorLive) markExtraSyncLocked(100.0);
        }
        setToastLocked("Imported AN1xEdit (.an1): " + file.getFileName());
        refreshSnapshotLocked();
        lastSession_.markDirty();
        return true;
    }

    // 2. Raw AN1xEdit binary voice/bank record (look for "AN1x" / "AN1P" magic or 1174-byte voice payload)
    size_t payloadOff = 0;
    if (n >= 16 && std::memcmp(data, "AN1x", 4) == 0) payloadOff = 16;
    if (n >= payloadOff + 0x0496u) {
        auto eb = board_.captureEditBuffer();
        const uint8_t* v0 = data + payloadOff;
        std::memcpy(eb.data() + 0x0000u, v0 + 0x0000u, std::min<size_t>(0x0368u, eb.size()));
        std::memcpy(eb.data() + (openan1x::AN1xBoard::kScene1Offset - openan1x::AN1xBoard::kEditBufOffset),
                    v0 + 0x0368u, openan1x::AN1xBoard::kSceneSize);
        std::memcpy(eb.data() + (openan1x::AN1xBoard::kScene2Offset - openan1x::AN1xBoard::kEditBufOffset),
                    v0 + 0x03DCu, openan1x::AN1xBoard::kSceneSize);
        std::memcpy(eb.data() + (openan1x::AN1xBoard::kStepSeqOffset - openan1x::AN1xBoard::kEditBufOffset),
                    v0 + 0x0450u, openan1x::AN1xBoard::kStepSeqSize);
        board_.restoreEditBuffer(eb);
        mirrorEditBufferToExtrasLocked();
        setToastLocked("Imported AN1xEdit Voice (.an1): " + file.getFileName());
        refreshSnapshotLocked();
        lastSession_.markDirty();
        return true;
    }
    return false;
}

bool OpenAN1xProcessor::exportCurrentVoiceSysex(const juce::File& file) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    const auto eb = board_.captureEditBuffer();
    // Inverse of decodeUserVoiceFrame: F0 43 00 5C 0F 16 11 <slot> 00 <payload...> <chk> F7
    std::vector<uint8_t> payload;
    payload.reserve(kAn1xWireFrameLen);
    payload.insert(payload.end(), eb.begin(), eb.begin() + kAn1xCommonLen);
    for (size_t i = kAn1xCommonLen; i < kAn1xCommonLen + kAn1xFreeEgSramLen; ++i) {
        payload.push_back(static_cast<uint8_t>(eb[i] >> 7));
        payload.push_back(eb[i]);
    }
    const size_t s1Off = openan1x::AN1xBoard::kScene1Offset - openan1x::AN1xBoard::kEditBufOffset;
    const size_t s2Off = openan1x::AN1xBoard::kScene2Offset - openan1x::AN1xBoard::kEditBufOffset;
    const size_t sqOff = openan1x::AN1xBoard::kStepSeqOffset - openan1x::AN1xBoard::kEditBufOffset;
    payload.insert(payload.end(), eb.begin() + s1Off, eb.begin() + s1Off + openan1x::AN1xBoard::kSceneSize);
    payload.insert(payload.end(), eb.begin() + s2Off, eb.begin() + s2Off + openan1x::AN1xBoard::kSceneSize);
    payload.insert(payload.end(), eb.begin() + sqOff, eb.begin() + sqOff + openan1x::AN1xBoard::kStepSeqSize);
    for (auto& b : payload) b &= 0x7Fu; // 7-bit SysEx safe

    std::vector<uint8_t> syx;
    syx.reserve(payload.size() + 12);
    syx.push_back(0xF0);
    syx.push_back(0x43); // SysEx manufacturer ID
    syx.push_back(0x00); // Device 1
    syx.push_back(0x5C); // AN1x Model ID
    const size_t chkStart = syx.size();
    const uint16_t byteCount = static_cast<uint16_t>(payload.size());
    syx.push_back(static_cast<uint8_t>((byteCount >> 7) & 0x7Fu));
    syx.push_back(static_cast<uint8_t>(byteCount & 0x7Fu));
    syx.push_back(0x11); // Internal voice address Hi
    syx.push_back(static_cast<uint8_t>(board_.getCurrentVoiceNumber() & 0x7F)); // Mid: voice slot
    syx.push_back(0x00); // Lo
    syx.insert(syx.end(), payload.begin(), payload.end());
    syx.push_back(an1xBulkChecksum(syx.data() + chkStart, syx.size() - chkStart));
    syx.push_back(0xF7);

    const bool ok = file.replaceWithData(syx.data(), syx.size());
    setToastLocked(ok ? ("Exported AN1x SysEx: " + file.getFileName()) : "SysEx export failed");
    refreshSnapshotLocked();
    return ok;
}

bool OpenAN1xProcessor::exportSramBackup(const juce::File& file) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    const auto& sram = board_.getSram();
    return file.replaceWithData(sram.data(), sram.size());
}

bool OpenAN1xProcessor::importSramBackup(const juce::File& file) {
    juce::MemoryBlock mb;
    if (!file.loadFileAsData(mb) || mb.getSize() != openan1x::AN1xBoard::kSramSize) return false;
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        board_.loadSram(static_cast<const uint8_t*>(mb.getData()), mb.getSize());
        bundledVoiceActive_ = false;
        if (board_.isRomLoaded()) {
            board_.reset(true);
            board_.bootToReady(265000);
            syncExtraBoardsFromPrimaryLocked();
        }
        refreshSnapshotLocked();
    }
    rebuildPatchManagerBanks();
    lastSession_.markDirty();
    return true;
}

suite::HardwareRomInfo OpenAN1xProcessor::buildHardwareRomInfo() const {
    std::lock_guard<std::mutex> lock(boardMutex_);
    suite::HardwareRomInfo info;
    info.isHardwareEmulator = true;
    info.expectedFiles = "AN1x OS v1.04 1 MB EPROM (.bin or .zip)";
    info.loadedPath = loadedRomPath_;
    info.sha256 = juce::String(loadedRomSha256_);
    info.crc32Hex = board_.isRomLoaded() ? juce::String::formatted("0x%08X", loadedRomCrc32_) : "";
    info.firmwareRevision = board_.isRomLoaded()
        ? (board_.getDualVop3Flag() ? "OS v1.04 | Dual YSS236 VOP3 (10v)" : "OS v1.04 | Single VOP3")
        : "No ROM Loaded";
    const bool expanded = expandedPoly_.load(std::memory_order_relaxed);
    info.dspTelemetry = juce::String::formatted(
        "H8/3002 @ 16 MHz + %dx VOP3 + YSS233 MDSP | Poly %dv | Load %.1f%%",
        expanded ? 2 * kNumBoards : 2,
        expanded ? openan1x::BoardVoiceRouter::kTotalVoices : openan1x::BoardVoiceRouter::kVoicesPerBoard,
        lastCpuPct_);
    return info;
}

void OpenAN1xProcessor::advanceOfflineMsLocked(double ms) {
    const int n = int(std::lround(ms * openan1x::AN1xBoard::kInternalSr * 0.001));
    float l = 0.0f, r = 0.0f;
    for (int i = 0; i < n; ++i) board_.stepSample48k(l, r);
}

void OpenAN1xProcessor::setPanelSwitch(openan1x::AN1xBoard::SwitchId sw, bool pressed) {
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        if (!board_.isRomLoaded()) return;
        const int prevVoice = board_.getCurrentVoiceNumber();
        board_.setPanelSwitch(sw, pressed);
        advanceOfflineMsLocked(pressed ? 45.0 : 35.0);
        if (!pressed) {
            const int curVoice = board_.getCurrentVoiceNumber();
            if (curVoice != prevVoice) {
                std::for_each(extraBoards_.begin(), extraBoards_.end(), [curVoice](auto& b) {
                    if (b && b->isRomLoaded()) sendProgramChange(*b, curVoice);
                });
            }
            mirrorEditBufferToExtrasLocked();
        }
        refreshSnapshotLocked();
    }
    if (!pressed) {
        updateHostDisplay(ChangeDetails().withProgramChanged(true).withNonParameterStateChanged(true));
        lastSession_.markDirty();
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
        board_.setPanelSwitch(openan1x::AN1xBoard::SwitchId::Scene1, true);
        board_.setPanelSwitch(openan1x::AN1xBoard::SwitchId::Scene2, true);
        advanceOfflineMsLocked(45.0);
        board_.setPanelSwitch(openan1x::AN1xBoard::SwitchId::Scene1, false);
        board_.setPanelSwitch(openan1x::AN1xBoard::SwitchId::Scene2, false);
        advanceOfflineMsLocked(35.0);
        mirrorEditBufferToExtrasLocked();
        refreshSnapshotLocked();
    }
    updateHostDisplay(ChangeDetails().withNonParameterStateChanged(true));
}

void OpenAN1xProcessor::triggerSceneStorePrompt(int scene1or2) {
    const auto targetSw = (scene1or2 == 2)
        ? openan1x::AN1xBoard::SwitchId::Scene2
        : openan1x::AN1xBoard::SwitchId::Scene1;
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        if (!board_.isRomLoaded()) return;
        board_.setPanelSwitch(openan1x::AN1xBoard::SwitchId::Store, true);
        board_.setPanelSwitch(targetSw, true);
        advanceOfflineMsLocked(45.0);
        board_.setPanelSwitch(targetSw, false);
        board_.setPanelSwitch(openan1x::AN1xBoard::SwitchId::Store, false);
        advanceOfflineMsLocked(35.0);
        setToastLocked("Scene Store (press + / YES to confirm)");
        refreshSnapshotLocked();
    }
    updateHostDisplay(ChangeDetails().withNonParameterStateChanged(true));
}

void OpenAN1xProcessor::triggerFirmwareSceneSwapPrompt() {
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        if (!board_.isRomLoaded()) return;
        board_.setPanelSwitch(openan1x::AN1xBoard::SwitchId::Store, true);
        board_.setPanelSwitch(openan1x::AN1xBoard::SwitchId::Scene1, true);
        board_.setPanelSwitch(openan1x::AN1xBoard::SwitchId::Scene2, true);
        advanceOfflineMsLocked(45.0);
        board_.setPanelSwitch(openan1x::AN1xBoard::SwitchId::Scene2, false);
        board_.setPanelSwitch(openan1x::AN1xBoard::SwitchId::Scene1, false);
        board_.setPanelSwitch(openan1x::AN1xBoard::SwitchId::Store, false);
        advanceOfflineMsLocked(35.0);
        setToastLocked("Scene Swap (press + / YES to confirm)");
        refreshSnapshotLocked();
    }
    updateHostDisplay(ChangeDetails().withNonParameterStateChanged(true));
}

void OpenAN1xProcessor::triggerDemoMode() {
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        if (!board_.isRomLoaded()) return;
        board_.setPanelSwitch(openan1x::AN1xBoard::SwitchId::Portamento, true);
        board_.setPanelSwitch(openan1x::AN1xBoard::SwitchId::Layer, true);
        advanceOfflineMsLocked(45.0);
        board_.setPanelSwitch(openan1x::AN1xBoard::SwitchId::Layer, false);
        board_.setPanelSwitch(openan1x::AN1xBoard::SwitchId::Portamento, false);
        advanceOfflineMsLocked(35.0);
        setToastLocked("Demo Mode (0-9 plays song, - / NO exits)");
        refreshSnapshotLocked();
    }
    updateHostDisplay(ChangeDetails().withNonParameterStateChanged(true));
}

void OpenAN1xProcessor::copyScene1To2() {
    std::lock_guard<std::mutex> lock(boardMutex_);
    board_.copyScene1To2();
    std::for_each(extraBoards_.begin(), extraBoards_.end(), [](auto& b) {
        if (b && b->isRomLoaded()) b->copyScene1To2();
    });
    markExtraSyncLocked(60.0);
    setToastLocked("Copied Scene 1 -> Scene 2");
    refreshSnapshotLocked();
    patchDirty_.store(true, std::memory_order_relaxed);
    lastSession_.markDirty();
}

void OpenAN1xProcessor::swapScenes() {
    std::lock_guard<std::mutex> lock(boardMutex_);
    board_.swapScenes();
    std::for_each(extraBoards_.begin(), extraBoards_.end(), [](auto& b) {
        if (b && b->isRomLoaded()) b->swapScenes();
    });
    markExtraSyncLocked(60.0);
    setToastLocked("Swapped Scene 1 <-> Scene 2");
    refreshSnapshotLocked();
    patchDirty_.store(true, std::memory_order_relaxed);
    lastSession_.markDirty();
}

void OpenAN1xProcessor::setHardwareKnob(int knob0to7, float norm0to1) {
    UiCmd c;
    c.type = UiCmd::Type::Knob;
    c.i1 = std::clamp(knob0to7, 0, 7);
    c.f1 = std::clamp(norm0to1, 0.0f, 1.0f);
    enqueueCmd(c);
    if (hwMidiLinkOut_) {
        static constexpr int kAn1xKnobCcs[8] = { 73, 75, 79, 72, 74, 71, 76, 77 };
        hwMidiLinkOut_->sendMessageNow(juce::MidiMessage::controllerEvent(
            1, kAn1xKnobCcs[c.i1], std::clamp(juce::roundToInt(c.f1 * 127.0f), 0, 127)));
    }
    patchDirty_.store(true, std::memory_order_relaxed);
    lastSession_.markDirty();
}

void OpenAN1xProcessor::setPitchBendWheel(float normMinus1ToPlus1) {
    UiCmd c;
    c.type = UiCmd::Type::PitchBend;
    c.f1 = std::clamp(normMinus1ToPlus1, -1.0f, 1.0f);
    enqueueCmd(c);
}

void OpenAN1xProcessor::setModWheel(float norm0to1) {
    UiCmd c;
    c.type = UiCmd::Type::ModWheel;
    c.f1 = std::clamp(norm0to1, 0.0f, 1.0f);
    enqueueCmd(c);
    if (auto* p = apvts.getParameter("mod_wheel"))
        p->setValueNotifyingHost(c.f1);
}

void OpenAN1xProcessor::setRibbonController(float x0to1, float z0to1, bool touched) {
    UiCmd c;
    c.type = UiCmd::Type::Ribbon;
    c.i1 = touched ? 1 : 0;
    c.f1 = std::clamp(x0to1, 0.0f, 1.0f);
    c.f2 = std::clamp(z0to1, 0.0f, 1.0f);
    enqueueCmd(c);
    auto* px = apvts.getParameter("ribbon_x");
    auto* pz = apvts.getParameter("ribbon_z");
    if (touched && !ribbonGestureOpen_) {
        if (px) px->beginChangeGesture();
        if (pz) pz->beginChangeGesture();
        ribbonGestureOpen_ = true;
    }
    if (px) px->setValueNotifyingHost(c.f1);
    if (pz) pz->setValueNotifyingHost(c.f2);
    if (!touched && ribbonGestureOpen_) {
        if (px) px->endChangeGesture();
        if (pz) pz->endChangeGesture();
        ribbonGestureOpen_ = false;
    }
}

uint8_t OpenAN1xProcessor::readEditBufferByte(size_t relOffset) const {
    if (relOffset >= openan1x::AN1xBoard::kEditBufSize) return 0;
    std::lock_guard<std::mutex> lock(boardMutex_);
    return board_.readSram(static_cast<uint32_t>(openan1x::AN1xBoard::kEditBufOffset + relOffset));
}

void OpenAN1xProcessor::writeEditBufferByte(size_t relOffset, uint8_t val) {
    if (relOffset >= openan1x::AN1xBoard::kEditBufSize) return;
    std::lock_guard<std::mutex> lock(boardMutex_);
    const uint32_t addr = static_cast<uint32_t>(openan1x::AN1xBoard::kEditBufOffset + relOffset);
    board_.writeSram(addr, val);
    std::for_each(extraBoards_.begin(), extraBoards_.end(), [addr, val](auto& b) {
        if (b && b->isRomLoaded()) b->writeSram(addr, val);
    });
    markExtraSyncLocked(60.0);
    patchDirty_.store(true, std::memory_order_relaxed);
    lastSession_.markDirty();
}

bool OpenAN1xProcessor::setHardwareMidiLink(const juce::String& deviceId) {
    hwMidiLinkOut_.reset();
    hwMidiLinkName_.clear();
    if (deviceId.isEmpty()) return true;
    hwMidiLinkOut_ = juce::MidiOutput::openDevice(deviceId);
    if (hwMidiLinkOut_ != nullptr) {
        hwMidiLinkName_ = hwMidiLinkOut_->getName();
        return true;
    }
    return false;
}

juce::String OpenAN1xProcessor::hardwareMidiLinkName() const {
    return hwMidiLinkName_.isEmpty() ? juce::String("Off") : hwMidiLinkName_;
}

void OpenAN1xProcessor::setExpandedPolyphony(bool enable) {
    expandedPoly_.store(enable, std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        if (!enable) {
            std::array<int, 16> chList{};
            std::iota(chList.begin(), chList.end(), 0);
            std::for_each(chList.begin(), chList.end(), [&](int ch) {
                const uint8_t susOff[3] = { static_cast<uint8_t>(0xB0u | ch), 64u, 0u };
                bool chTouched = voiceRouter_.isSustainDown(ch);
                std::array<int, 128> notes{};
                std::iota(notes.begin(), notes.end(), 0);
                std::for_each(notes.begin(), notes.end(), [&](int n) {
                    const int owner = voiceRouter_.noteOwner(ch, n);
                    if (owner <= 0 || owner >= kNumBoards) return;
                    const size_t eIdx = static_cast<size_t>(owner - 1);
                    if (extraBoards_[eIdx] && extraBoards_[eIdx]->isRomLoaded()) {
                        const uint8_t off[3] = { static_cast<uint8_t>(0x80u | ch), static_cast<uint8_t>(n), 0u };
                        extraBoards_[eIdx]->sendMidiMessage(off, 3);
                        chTouched = true;
                    }
                    const size_t chIdx = static_cast<size_t>(ch);
                    if (n < 64) activeNotesChLo_[chIdx] &= ~(1ULL << n);
                    if (n >= 64) activeNotesChHi_[chIdx] &= ~(1ULL << (n - 64));
                });
                if (chTouched) broadcastMidiToExtrasLocked(susOff, 3, 40.0);
            });
            voiceRouter_.clearExtraBoards();
        }
        if (enable && board_.isRomLoaded()) {
            const bool needInit = std::any_of(extraBoards_.begin(), extraBoards_.end(), [](const auto& b) noexcept {
                return !b || !b->isRomLoaded();
            });
            if (needInit) {
                const bool canCloneQuiet = voiceRouter_.totalActiveNotes() == 0
                                           && board_.getPeakL() < 1.0e-4f
                                           && board_.getPeakR() < 1.0e-4f;
                if (canCloneQuiet) {
                    syncExtraBoardsFromPrimaryLocked();
                }
                if (!canCloneQuiet) {
                    const auto& rom = board_.getRom();
                    const auto& sram = board_.getSram();
                    const auto eb = board_.captureEditBuffer();
                    const int curVoice = board_.getCurrentVoiceNumber();
                    size_t idx = 0;
                    std::for_each(extraBoards_.begin(), extraBoards_.end(), [&](auto& b) {
                        const size_t eIdx = idx++;
                        if (b && b->isRomLoaded()) return;
                        b = std::make_unique<openan1x::AN1xBoard>();
                        b->setHostSampleRate(sampleRate_);
                        if (!b->loadRom(rom.data(), rom.size())) return;
                        b->loadSram(sram.data(), sram.size());
                        b->reset(true);
                        b->bootToReady(265000);
                        if (b->getCurrentVoiceNumber() != curVoice) sendProgramChange(*b, curVoice);
                        b->restoreEditBuffer(eb);
                        b->setMasterGain(board_.getMasterGain());
                        b->setEffectsEnabled(board_.getEffectsEnabled());
                        b->setPitchBend(pitchBendUi_);
                        b->setModWheel(modWheelUi_);
                        b->setRibbon(ribbonXUi_, ribbonZUi_, ribbonTouchedUi_);
                        extraState_[eIdx].syncSamples = 0;
                        extraState_[eIdx].tailSamples = 0;
                    });
                }
            }
        }
    }
    lastSession_.markDirty();
}

void OpenAN1xProcessor::triggerFactoryReset() {
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        if (!board_.isRomLoaded()) return;
        board_.factoryReset();
        editRotaryPos_ = 0;
        bundledVoiceActive_ = false;
        board_.bootToReady(265000);
        syncExtraBoardsFromPrimaryLocked();
        setToastLocked("Factory SRAM Restored (128 Voices)");
        refreshSnapshotLocked();
    }
    rebuildPatchManagerBanks();
    updateHostDisplay(ChangeDetails().withProgramChanged(true).withNonParameterStateChanged(true));
    lastSession_.markDirty();
}

void OpenAN1xProcessor::triggerDiagnosticMode() {
    std::lock_guard<std::mutex> lock(boardMutex_);
    if (!board_.isRomLoaded()) return;
    board_.bootDiagnosticMode();
    editRotaryPos_ = 0;
    setToastLocked("AN1x Diagnostic Test Mode (0 + - + +)");
    refreshSnapshotLocked();
}

void OpenAN1xProcessor::triggerAuditionChord(bool down) {
    auditionDown_ = down;
    static constexpr uint8_t kChord[4] = { 57, 64, 67, 72 };
    for (uint8_t n : kChord)
        sendVirtualMidi(down ? juce::MidiMessage::noteOn(1, n, juce::uint8(108))
                             : juce::MidiMessage::noteOff(1, n, juce::uint8(0)));
}

void OpenAN1xProcessor::sendAllNotesOff() {
    auditionDown_ = false;
    keyboardState.reset();
    midiCc_.clearPerformance();
    UiCmd c;
    c.type = UiCmd::Type::Panic;
    enqueueCmd(c);
}

void OpenAN1xProcessor::sendVirtualMidi(const juce::MidiMessage& msg) {
    if (msg.getRawDataSize() <= 0 || msg.getRawDataSize() > 3) return;
    UiCmd c;
    c.type = UiCmd::Type::VirtualMidi;
    c.midiLen = static_cast<uint8_t>(msg.getRawDataSize());
    std::memcpy(c.midiBytes, msg.getRawData(), c.midiLen);
    enqueueCmd(c);
}

void OpenAN1xProcessor::setToastLocked(const juce::String& msg) {
    copyStr(statusToastBuf_, msg.toRawUTF8());
    toastFramesRemaining_ = int(sampleRate_ > 0.0 ? sampleRate_ * 3.0 : 144000.0);
}

void OpenAN1xProcessor::refreshSnapshotLocked() {
    UiSnapshotPod s;
    s.romLoaded = board_.isRomLoaded();
    s.dualVop3  = board_.getDualVop3Flag() != 0;
    s.displayOn = board_.getLcd().isDisplayOn();
    if (s.romLoaded) {
        const auto txt = board_.getLcdText();
        copyStr(s.lcdText, txt.c_str());
    } else {
        copyStr(s.lcdText, "LOAD AN1x ROM  ");
    }
    for (int ch = 0; ch < 8; ++ch)
        for (int row = 0; row < 8; ++row)
            s.cgram[static_cast<size_t>(ch)][static_cast<size_t>(row)] = board_.getLcd().getCgram(uint8_t(ch * 8 + row));

    s.currentVoice = board_.getCurrentVoiceNumber();
    if (s.romLoaded) {
        const auto vn = board_.getCurrentVoiceName();
        copyStr(s.currentVoiceName, vn.c_str());
    } else {
        copyStr(s.currentVoiceName, "---");
    }
    copyStr(s.romFilename, loadedRomFilename_);
    copyStr(s.statusToast, statusToastBuf_);

    s.ledScene1 = s.romLoaded && board_.isLedLit(openan1x::AN1xBoard::LedId::Scene1);
    s.ledScene2 = s.romLoaded && board_.isLedLit(openan1x::AN1xBoard::LedId::Scene2);
    static constexpr openan1x::AN1xBoard::LedId kGroupLeds[8] = {
        openan1x::AN1xBoard::LedId::PtLfo,  openan1x::AN1xBoard::LedId::SyncFm,
        openan1x::AN1xBoard::LedId::Vco1,   openan1x::AN1xBoard::LedId::Vco2,
        openan1x::AN1xBoard::LedId::MixVcf, openan1x::AN1xBoard::LedId::Vcf,
        openan1x::AN1xBoard::LedId::Vca,    openan1x::AN1xBoard::LedId::Assign
    };
    for (int i = 0; i < 8; ++i)
        s.ledKnobGroup[static_cast<size_t>(i)] = s.romLoaded && board_.isLedLit(kGroupLeds[i]);
    if (board_.isRomLoaded()) {
        const int hwRotary = board_.getRotaryPosition();
        editRotaryPos_ = (hwRotary >= 0) ? hwRotary : 0;
    }
    s.editRotaryPos = editRotaryPos_;

    s.peakL = std::max(board_.getPeakL(), safetyLimiter_.peakL());
    s.peakR = std::max(board_.getPeakR(), safetyLimiter_.peakR());
    s.limiterGrDb = safetyLimiter_.gainReductionDb();
    s.clipped = safetyLimiter_.clipped();
    s.cpuLoadPct = lastCpuPct_;
    s.pitchBend = pitchBendUi_;
    s.modWheel = modWheelUi_;
    s.ribbonX = ribbonXUi_;
    s.ribbonZ = ribbonZUi_;
    s.ribbonTouched = ribbonTouchedUi_;

    int totalActiveVoices = 0;
    std::array<int, 10> vIdx{};
    std::iota(vIdx.begin(), vIdx.end(), 0);
    std::for_each(vIdx.begin(), vIdx.end(), [&](int v) {
        float maxLvl = board_.getVoiceLevel(v);
        if (maxLvl > 0.01f) ++totalActiveVoices;
        std::for_each(extraBoards_.begin(), extraBoards_.end(), [&](const auto& b) {
            if (!b || !b->isRomLoaded()) return;
            const float lvl = b->getVoiceLevel(v);
            if (lvl > 0.01f) ++totalActiveVoices;
            if (lvl > maxLvl) maxLvl = lvl;
        });
        s.voiceLevels[static_cast<size_t>(v)] = maxLvl;
    });
    s.activeVoices = totalActiveVoices;
    board_.copyScopeSamples(s.scope.data(), openan1x::AN1xBoard::kScopeSize);

    const auto& fx = board_.getMdsp().getParams();
    s.variType = fx.variType;
    s.variWet  = fx.variWet;
    s.delayLvl = fx.delayLvl;
    s.revLvl   = fx.revLvl;

    currentProgramAtomic_.store(s.currentVoice, std::memory_order_relaxed);
    const uint64_t namesGen = (board_.getVoiceRegionWriteCount() << 1) | (s.romLoaded ? 1ULL : 0ULL);
    if (namesGen != lastVoiceNamesHash_) {
        lastVoiceNamesHash_ = namesGen;
        VoiceNameCache cache;
        cache.romLoaded = s.romLoaded;
        int voiceIdx = 0;
        while (s.romLoaded && voiceIdx < 128) {
            const auto vn = board_.getVoiceName(voiceIdx);
            copyStr(cache.names[voiceIdx], vn.c_str());
            ++voiceIdx;
        }
        voiceNamesBuf_.publish(cache);
    }

    snapPodBuf_.publish(s);
}

OpenAN1xProcessor::UiSnapshot OpenAN1xProcessor::getUiSnapshot() const {
    const auto pod = snapPodBuf_.read();
    UiSnapshot out;
    out.lcdText = juce::String(pod.lcdText);
    out.cgram = pod.cgram;
    out.displayOn = pod.displayOn;
    out.romLoaded = pod.romLoaded;
    out.dualVop3 = pod.dualVop3;
    out.currentVoice = pod.currentVoice;
    out.currentVoiceName = juce::String(pod.currentVoiceName).trimEnd();
    out.romFilename = juce::String(pod.romFilename);
    out.statusToast = juce::String(pod.statusToast);
    out.ledScene1 = pod.ledScene1;
    out.ledScene2 = pod.ledScene2;
    out.ledKnobGroup = pod.ledKnobGroup;
    out.editRotaryPos = pod.editRotaryPos;
    out.peakL = pod.peakL;
    out.peakR = pod.peakR;
    out.limiterGrDb = pod.limiterGrDb;
    out.clipped = pod.clipped;
    out.cpuLoadPct = pod.cpuLoadPct;
    out.pitchBend = pod.pitchBend;
    out.modWheel = pod.modWheel;
    out.ribbonX = pod.ribbonX;
    out.ribbonZ = pod.ribbonZ;
    out.ribbonTouched = pod.ribbonTouched;
    out.voiceLevels = pod.voiceLevels;
    out.activeVoices = pod.activeVoices;
    out.scope = pod.scope;
    out.variType = pod.variType;
    out.variWet = pod.variWet;
    out.delayLvl = pod.delayLvl;
    out.revLvl = pod.revLvl;
    return out;
}

void OpenAN1xProcessor::applyExtendedSettings(const suite::ExtendedSettings& next) {
    extSettings_ = next;
    rtSettings_.publish(extSettings_.rt);
    const auto mode = suite::SafetyLimiter::effectiveMode(extSettings_.rt.limiterMode, extSettings_.rt.zeroLatencyMode);
    safetyLimiter_.setMode(mode);
    safetyLimiter_.setCeilingDb(extSettings_.rt.limiterCeilingDb);
    safetyLimiter_.setMasterVolumeDb(extSettings_.rt.masterVolumeDb);
    setLatencySamples(suite::SafetyLimiter::latencyForMode(mode));
    lastSession_.markDirty();
}

void OpenAN1xProcessor::rebuildPatchManagerBanks() {
    std::vector<suite::BankRecord> banks;
    banks.push_back(buildBundledBank());
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        suite::BankRecord romBank;
        romBank.id = kFactoryRomBankId;
        romBank.name = "AN1x Factory ROM (128 Voices)";
        romBank.kind = suite::BankKind::HardwareRom;
        romBank.readOnly = true;
        romBank.originalIndex = 1;
        if (board_.isRomLoaded()) {
            romBank.patches.reserve(kAn1xBankSlots);
            std::array<uint8_t, kAn1xSramVoiceLen> voice{};
            for (int i = 0; i < static_cast<int>(kAn1xBankSlots); ++i) {
                suite::PatchRecord rec;
                rec.uri = "rom_factory::" + juce::String::formatted("%03d", i + 1);
                rec.bankId = romBank.id;
                rec.bankIndex = 1;
                rec.slotIndex = i;
                const auto trimmed = juce::String(board_.getFactoryVoiceName(i)).trim();
                const auto nm = trimmed.isNotEmpty() ? trimmed : juce::String::formatted("Voice %03d", i + 1);
                rec.name = juce::String::formatted("%03d ", i + 1) + nm;
                rec.readOnly = true;
                if (board_.readFactoryVoice(i, voice.data())) {
                    rec.stdCategory = categoryForBundledVoice(voice[0x0Au], nm);
                    rec.contentHash = suite::fnv1a64(voice.data(), voice.size());
                }
                romBank.patches.push_back(std::move(rec));
            }
        }
        banks.push_back(std::move(romBank));

        suite::BankRecord hwBank;
        hwBank.id = "sram_voices";
        hwBank.name = "AN1x SRAM Bank (128 Voices)";
        hwBank.kind = suite::BankKind::HardwareRom;
        hwBank.readOnly = true;
        hwBank.originalIndex = 2;
        const auto& sram = board_.getSram();
        for (int i = 0; i < 128; ++i) {
            suite::PatchRecord rec;
            rec.uri = "sram::" + juce::String::formatted("%03d", i + 1);
            rec.bankId = hwBank.id;
            rec.bankIndex = 2;
            rec.slotIndex = i;
            const auto nm = board_.isRomLoaded()
                ? juce::String(board_.getVoiceName(i)).trim()
                : juce::String::formatted("Voice %03d", i + 1);
            rec.name = juce::String::formatted("%03d ", i + 1) + nm;
            rec.stdCategory = "Lead";
            rec.readOnly = true;
            const size_t off = static_cast<size_t>(i) * 0x0496u;
            if (off + 0x0496u <= sram.size())
                rec.contentHash = suite::fnv1a64(sram.data() + off, 0x0496u);
            hwBank.patches.push_back(std::move(rec));
        }
        banks.push_back(std::move(hwBank));
    }

    auto scanFolder = [&](const juce::String& bankId, const juce::String& bankName, const juce::File& folder, int idx, bool readOnly = false) {
        suite::BankRecord b;
        b.id = bankId;
        b.name = bankName;
        b.kind = suite::BankKind::User;
        b.readOnly = readOnly;
        b.originalIndex = idx;
        b.folderPath = folder;
        const auto files = suite::PatchBankManager::collectPatchFiles(
            folder, ".an1xpatch;.an1;.syx;.xml", patchManager_.zipCacheDirectory(), true);
        int slot = 0;
        for (const auto& f : files) {
            suite::PatchRecord rec;
            rec.uri = bankId + "::" + juce::String(slot) + "::" + f.getFileNameWithoutExtension();
            rec.bankId = bankId;
            rec.bankIndex = idx;
            rec.slotIndex = slot++;
            rec.name = f.getFileNameWithoutExtension();
            rec.stdCategory = suite::mapNativeCategoryToStandard({}, rec.name);
            rec.readOnly = readOnly;
            rec.sourceFile = f;
            juce::MemoryBlock bytes;
            if (f.loadFileAsData(bytes) && bytes.getSize() > 0)
                rec.contentHash = suite::fnv1a64(bytes.getData(), bytes.getSize());
            b.patches.push_back(std::move(rec));
        }
        banks.push_back(std::move(b));
    };

    int nextIdx = 3;
    scanFolder("user_default", "User Patches", userBanksRoot_.getChildFile("User"), nextIdx++);
    if (userBanksRoot_.isDirectory()) {
        // Also pick up loose .syx/.an1/.an1xpatch/.zip files dropped directly in UserBanks\.
        const auto rootFiles = suite::PatchBankManager::collectPatchFiles(
            userBanksRoot_, ".an1xpatch;.an1;.syx;.xml", patchManager_.zipCacheDirectory(), false);
        if (!rootFiles.empty()) {
            suite::BankRecord rootBank;
            rootBank.id = "user_root";
            rootBank.name = "UserBanks Root";
            rootBank.kind = suite::BankKind::User;
            rootBank.readOnly = false;
            rootBank.originalIndex = nextIdx;
            rootBank.folderPath = userBanksRoot_;
            int slot = 0;
            for (const auto& f : rootFiles) {
                suite::PatchRecord rec;
                rec.uri = "user_root::" + juce::String(slot) + "::" + f.getFileNameWithoutExtension();
                rec.bankId = rootBank.id;
                rec.bankIndex = nextIdx;
                rec.slotIndex = slot++;
                rec.name = f.getFileNameWithoutExtension();
                rec.stdCategory = suite::mapNativeCategoryToStandard({}, rec.name);
                rec.readOnly = false;
                rec.sourceFile = f;
                juce::MemoryBlock bytes;
                if (f.loadFileAsData(bytes) && bytes.getSize() > 0)
                    rec.contentHash = suite::fnv1a64(bytes.getData(), bytes.getSize());
                rootBank.patches.push_back(std::move(rec));
            }
            banks.push_back(std::move(rootBank));
            ++nextIdx;
        }
        for (const auto& sub : userBanksRoot_.findChildFiles(juce::File::findDirectories, false)) {
            if (sub.getFileName() == "User") continue;
            scanFolder("user_" + sub.getFileName(), sub.getFileName(), sub, nextIdx++);
        }
    }
    for (const auto& src : patchManager_.externalSources()) {
        if (!src.enabled) continue;
        const juce::File target(src.path);
        if (!target.exists()) continue;
        scanFolder("ext_" + src.id, target.getFileNameWithoutExtension(), target, nextIdx++, true);
    }
    patchManager_.setBanks(std::move(banks));
}

bool OpenAN1xProcessor::loadVoiceIntoEditBuffer(const std::array<uint8_t, openan1x::AN1xBoard::kVoiceSramSize>& voice,
                                                int slot, const juce::String& name) {
    if (slot < 0 || static_cast<size_t>(slot) >= kAn1xBankSlots) return false;
    {
        std::unique_lock<std::mutex> lock(boardMutex_);
        if (!board_.isRomLoaded()) {
            setToastLocked("Load AN1x ROM before loading preset");
            refreshSnapshotLocked();
            return false;
        }
        const size_t off = static_cast<size_t>(slot) * kAn1xSramVoiceLen;
        const auto& sram = board_.getSram();
        bool matchesSram = off + kAn1xSramVoiceLen <= sram.size()
                           && std::memcmp(sram.data() + off, voice.data(), kAn1xSramVoiceLen) == 0;
        if (matchesSram) {
            matchesSram = std::all_of(extraBoards_.begin(), extraBoards_.end(), [&](const auto& b) {
                if (!b || !b->isRomLoaded()) return true;
                const auto& expSram = b->getSram();
                return off + kAn1xSramVoiceLen <= expSram.size()
                       && std::memcmp(expSram.data() + off, voice.data(), kAn1xSramVoiceLen) == 0;
            });
        }
        if (matchesSram) {
            lock.unlock();
            setCurrentProgram(slot);
            return true;
        }
        loadVoiceViaScratchSlot(board_, voice, slot);
        const bool canCloneQuiet = voiceRouter_.totalActiveNotes() == 0
                                   && board_.getPeakL() < 1.0e-4f
                                   && board_.getPeakR() < 1.0e-4f;
        if (canCloneQuiet) syncExtraBoardsFromPrimaryLocked();
        if (!canCloneQuiet) {
            std::for_each(extraBoards_.begin(), extraBoards_.end(), [&](auto& b) {
                if (b && b->isRomLoaded()) loadVoiceViaScratchSlot(*b, voice, slot);
            });
        }
        bundledVoiceActive_ = true;
        setToastLocked("Loaded preset: " + name);
        refreshSnapshotLocked();
    }
    patchDirty_.store(false, std::memory_order_relaxed);
    updateHostDisplay(ChangeDetails().withProgramChanged(true).withNonParameterStateChanged(true));
    lastSession_.markDirty();
    return true;
}

bool OpenAN1xProcessor::loadPatchRecord(const suite::PatchRecord& rec) {
    if (rec.bankId == "sram_voices") {
        setCurrentProgram(rec.slotIndex);
        if (wrapperType != wrapperType_Undefined) patchManager_.recordRecent(rec.uri);
        return true;
    }
    if (rec.bankId == kBundledBankId) {
        const uint8_t* frame = bundledVoiceFrame(rec.slotIndex);
        std::array<uint8_t, kAn1xSramVoiceLen> voice{};
        const bool ok = decodeUserVoiceFrame(frame, voice)
                        && loadVoiceIntoEditBuffer(voice, rec.slotIndex, parseVoiceName(frame, rec.slotIndex));
        if (ok && wrapperType != wrapperType_Undefined) patchManager_.recordRecent(rec.uri);
        return ok;
    }
    if (rec.bankId == kFactoryRomBankId) {
        std::array<uint8_t, kAn1xSramVoiceLen> voice{};
        juce::String voiceName;
        bool haveVoice = false;
        {
            std::lock_guard<std::mutex> lock(boardMutex_);
            if (board_.readFactoryVoice(rec.slotIndex, voice.data())) {
                const auto trimmed = juce::String(board_.getFactoryVoiceName(rec.slotIndex)).trim();
                voiceName = trimmed.isNotEmpty() ? trimmed : juce::String::formatted("Voice %03d", rec.slotIndex + 1);
                haveVoice = true;
            } else if (!board_.isRomLoaded()) {
                setToastLocked("Load AN1x ROM before loading preset");
                refreshSnapshotLocked();
            }
        }
        const bool ok = haveVoice && loadVoiceIntoEditBuffer(voice, rec.slotIndex, voiceName);
        if (ok && wrapperType != wrapperType_Undefined) patchManager_.recordRecent(rec.uri);
        return ok;
    }
    if (!rec.sourceFile.existsAsFile()) return false;
    const bool ok = importPatchFile(rec.sourceFile);
    if (ok && wrapperType != wrapperType_Undefined) patchManager_.recordRecent(rec.uri);
    return ok;
}

bool OpenAN1xProcessor::saveCurrentPatchToUserBank(const juce::String& name, const juce::String& bankId) {
    const auto clean = name.trim().retainCharacters("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 _-");
    if (clean.isEmpty()) return false;
    juce::File folder = userBanksRoot_.getChildFile("User");
    for (const auto& b : patchManager_.banks()) {
        if (!b.readOnly && b.id == bankId && b.folderPath != juce::File()) {
            folder = b.folderPath;
            break;
        }
    }
    if (!folder.createDirectory()) return false;
    const auto mb = capturePatchStateBlock();
    if (!folder.getChildFile(clean + ".an1xpatch").replaceWithData(mb.getData(), mb.getSize())) return false;
    lastSavedBlock_ = mb;
    patchDirty_.store(false, std::memory_order_relaxed);
    rebuildPatchManagerBanks();
    return true;
}

void OpenAN1xProcessor::revertToSavedPatch() {
    if (lastSavedBlock_.getSize() > 0) {
        applyPatchStateBlock(lastSavedBlock_);
        patchDirty_.store(false, std::memory_order_relaxed);
    }
}

void OpenAN1xProcessor::initPatch() {
    for (int i = 0; i < 8; ++i) {
        if (auto* p = apvts.getParameter(kKnobIds[i]))
            p->setValueNotifyingHost(0.5f);
    }
    patchDirty_.store(false, std::memory_order_relaxed);
    lastSession_.markDirty();
}

void OpenAN1xProcessor::mutateCurrentPatch(float amount) {
    suite::PatchBankManager::mutateApvtsParameters(
        apvts, std::clamp(amount, 0.05f, 1.0f),
        [this](const juce::String& id) { return midiCc_.isLocked(id); },
        [](const juce::String& id) {
            return id == "master_volume" || id == "fx_enabled" || id.startsWith("openam_unison_");
        },
        static_cast<uint32_t>(juce::Time::getMillisecondCounter()));
    patchDirty_.store(true, std::memory_order_relaxed);
    lastSession_.markDirty();
}

void OpenAN1xProcessor::copyPatchToClipboard() {
    clipboardBlock_ = capturePatchStateBlock();
}

bool OpenAN1xProcessor::pastePatchFromClipboard() {
    if (clipboardBlock_.getSize() == 0) return false;
    applyPatchStateBlock(clipboardBlock_, true);
    patchDirty_.store(true, std::memory_order_relaxed);
    lastSession_.markDirty();
    return true;
}

bool OpenAN1xProcessor::importPatchFile(const juce::File& file) {
    if (!file.existsAsFile()) return false;
    const auto ext = file.getFileExtension().toLowerCase();
    if (ext == ".syx") return loadSysexFromFile(file);
    if (ext == ".an1") return loadAn1File(file);
    if (ext == ".an1xpatch") {
        juce::MemoryBlock mb;
        if (!file.loadFileAsData(mb)) return false;
        applyPatchStateBlock(mb, true);
        return true;
    }
    if (ext == ".zip") {
        if (loadRomFromFile(file, true)) return true;
        const auto dest = userBanksRoot_.getChildFile(file.getFileNameWithoutExtension());
        std::vector<juce::File> extracted;
        if (suite::PatchBankManager::extractZipToFolder(file, dest, extracted)) {
            rebuildPatchManagerBanks();
            return true;
        }
        return false;
    }
    if (ext == ".bin" || ext == ".rom") return loadRomFromFile(file, true);
    return false;
}

bool OpenAN1xProcessor::exportPatchPackZip(const juce::File& destZip) {
    std::vector<juce::File> files;
    if (userBanksRoot_.isDirectory()) {
        juce::Array<juce::File> found;
        userBanksRoot_.findChildFiles(found, juce::File::findFiles, true, "*.an1xpatch;*.syx;*.an1");
        for (const auto& f : found) files.push_back(f);
    }
    if (files.empty()) {
        const auto tmp = juce::File::getSpecialLocation(juce::File::tempDirectory)
                             .getChildFile("OpenAM-AN1x-" + juce::String(juce::Time::currentTimeMillis()) + ".syx");
        if (exportCurrentVoiceSysex(tmp)) {
            files.push_back(tmp);
            const bool ok = suite::PatchBankManager::exportFilesToZip(destZip, files);
            tmp.deleteFile();
            return ok;
        }
        return false;
    }
    return suite::PatchBankManager::exportFilesToZip(destZip, files);
}

bool OpenAN1xProcessor::createUserPatchBank(const juce::String& name) {
    const auto clean = name.trim().retainCharacters("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 _-");
    if (clean.isEmpty() || !userBanksRoot_.createDirectory()) return false;
    if (!userBanksRoot_.getChildFile(clean).createDirectory()) return false;
    rebuildPatchManagerBanks();
    return true;
}

bool OpenAN1xProcessor::renameUserPatchBank(const juce::String& bankId, const juce::String& newName) {
    const auto clean = newName.trim().retainCharacters("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 _-");
    if (clean.isEmpty() || bankId == kBundledBankId || bankId == kFactoryRomBankId || bankId == "sram_voices" || bankId == "user_default") return false;
    for (const auto& b : patchManager_.banks()) {
        if (b.id != bankId || b.readOnly || !b.folderPath.isDirectory()) continue;
        const auto target = b.folderPath.getSiblingFile(clean);
        if (target.exists() || !b.folderPath.moveFileTo(target)) return false;
        rebuildPatchManagerBanks();
        return true;
    }
    return false;
}

bool OpenAN1xProcessor::duplicateUserPatchBank(const juce::String& bankId) {
    if (bankId == kBundledBankId || bankId == kFactoryRomBankId || bankId == "sram_voices") return false;
    for (const auto& b : patchManager_.banks()) {
        if (b.id != bankId || !b.folderPath.isDirectory()) continue;
        if (!userBanksRoot_.createDirectory()) return false;
        const auto target = userBanksRoot_.getNonexistentChildFile(b.name + " Copy", "");
        if (!b.folderPath.copyDirectoryTo(target)) return false;
        rebuildPatchManagerBanks();
        return true;
    }
    return false;
}

bool OpenAN1xProcessor::deleteUserPatchBank(const juce::String& bankId) {
    if (bankId == kBundledBankId || bankId == kFactoryRomBankId || bankId == "sram_voices" || bankId == "user_default") return false;
    for (const auto& b : patchManager_.banks()) {
        if (b.id != bankId || b.readOnly || !b.folderPath.isDirectory()) continue;
        if (!b.folderPath.deleteRecursively()) return false;
        rebuildPatchManagerBanks();
        return true;
    }
    return false;
}

juce::MemoryBlock OpenAN1xProcessor::capturePatchStateBlock(bool tryLock) {
    std::array<uint8_t, openan1x::AN1xBoard::kEditBufSize> eb{};
    {
        std::unique_lock<std::mutex> lock(boardMutex_, std::defer_lock);
        if (tryLock && !lock.try_lock())
            return {};
        if (!tryLock)
            lock.lock();
        eb = board_.captureEditBuffer();
    }
    juce::ValueTree t("AN1xPatch");
    t.addChild(apvts.copyState(), -1, nullptr);
    t.setProperty("editBuf", juce::MemoryBlock(eb.data(), eb.size()), nullptr);
    juce::MemoryBlock mb;
    juce::MemoryOutputStream mos(mb, false);
    t.writeToStream(mos);
    return mb;
}

void OpenAN1xProcessor::applyPatchStateBlock(const juce::MemoryBlock& mb, bool preserveLocked) {
    if (mb.getSize() == 0) return;
    auto t = juce::ValueTree::readFromData(mb.getData(), mb.getSize());
    if (!t.isValid()) return;
    std::vector<std::pair<juce::RangedAudioParameter*, float>> preserved;
    if (preserveLocked) {
        const bool lockMaster = extSettings_.rt.lockMasterSection;
        for (auto* p : getParameters()) {
            if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(p)) {
                const auto id = ranged->getParameterID();
                if (midiCc_.isLocked(id) || (lockMaster && id == "master_volume"))
                    preserved.emplace_back(ranged, ranged->getValue());
            }
        }
    }
    if (auto paramsTree = t.getChildWithName(apvts.state.getType()); paramsTree.isValid())
        apvts.replaceState(paramsTree.createCopy());
    for (const auto& [ranged, val] : preserved)
        ranged->setValueNotifyingHost(val);
    if (const auto* eb = t.getProperty("editBuf").getBinaryData();
        eb != nullptr && eb->getSize() == openan1x::AN1xBoard::kEditBufSize) {
        std::array<uint8_t, openan1x::AN1xBoard::kEditBufSize> buf{};
        std::memcpy(buf.data(), eb->getData(), buf.size());
        std::lock_guard<std::mutex> lock(boardMutex_);
        board_.restoreEditBuffer(buf);
        mirrorEditBufferToExtrasLocked();
        refreshSnapshotLocked();
    }
}

bool OpenAN1xProcessor::performUndo() {
    juce::MemoryBlock state;
    if (!undo_.undo(state)) return false;
    applyPatchStateBlock(state);
    lastSession_.markDirty();
    return true;
}

bool OpenAN1xProcessor::performRedo() {
    juce::MemoryBlock state;
    if (!undo_.redo(state)) return false;
    applyPatchStateBlock(state);
    lastSession_.markDirty();
    return true;
}

bool OpenAN1xProcessor::canUndo() const { return undo_.canUndo(); }
bool OpenAN1xProcessor::canRedo() const { return undo_.canRedo(); }

void OpenAN1xProcessor::selectAbSlot(int slot) {
    abSlots_.selectSlot(
        slot,
        [this]() { return capturePatchStateBlock(); },
        [this](const juce::MemoryBlock& mb) { applyPatchStateBlock(mb); });
    lastSession_.markDirty();
}

void OpenAN1xProcessor::copyActiveAbSlot() {
    abSlots_.copyActiveToOther([this]() { return capturePatchStateBlock(); });
    lastSession_.markDirty();
}

juce::File OpenAN1xProcessor::renderPreviewWav() {
    constexpr int kRate = 48000;
    constexpr int kFrames = kRate * 2;
    juce::AudioBuffer<float> buf(2, kFrames);
    buf.clear();
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        if (board_.isRomLoaded()) {
            const uint8_t on[3] = { 0x90, 60, 100 };
            const uint8_t off[3] = { 0x80, 60, 0 };
            board_.sendMidiMessage(on, 3);
            board_.renderAudio(buf.getWritePointer(0), buf.getWritePointer(1), kRate);
            board_.sendMidiMessage(off, 3);
            board_.renderAudio(buf.getWritePointer(0) + kRate, buf.getWritePointer(1) + kRate, kRate);
        }
    }
    auto dir = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("OpenAM-AN1x");
    dir.createDirectory();
    auto file = dir.getNonexistentChildFile("OpenAM-AN1x-preview", ".wav", false);
    if (file.existsAsFile())
        file.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> os(file.createOutputStream());
    if (!os) return {};
    if (auto writer = wav.createWriterFor(
            os, juce::AudioFormatWriterOptions().withSampleRate(kRate).withNumChannels(2).withBitsPerSample(24))) {
        writer->writeFromAudioSampleBuffer(buf, 0, kFrames);
        return file;
    }
    return {};
}

juce::File OpenAN1xProcessor::renderStepSeqMidiClip() {
    juce::MidiFile mf;
    mf.setTicksPerQuarterNote(480);
    juce::MidiMessageSequence seq;
    const size_t seqBase = openan1x::AN1xBoard::kStepSeqOffset - openan1x::AN1xBoard::kEditBufOffset;
    static constexpr int kFallbackNotes[16] = { 48, 55, 60, 63, 67, 63, 60, 55, 48, 53, 58, 62, 65, 62, 58, 53 };
    for (int i = 0; i < 16; ++i) {
        const uint8_t rawNote = readEditBufferByte(seqBase + static_cast<size_t>(i));
        const int note = (rawNote >= 24 && rawNote <= 108) ? static_cast<int>(rawNote) : kFallbackNotes[i];
        const double t0 = static_cast<double>(i * 120);
        seq.addEvent(juce::MidiMessage::noteOn(1, note, static_cast<juce::uint8>(100)), t0);
        seq.addEvent(juce::MidiMessage::noteOff(1, note, static_cast<juce::uint8>(0)), t0 + 96.0);
    }
    seq.updateMatchedPairs();
    mf.addTrack(seq);
    auto dir = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("OpenAM-AN1x");
    dir.createDirectory();
    auto file = dir.getNonexistentChildFile("OpenAM-AN1x-stepseq", ".mid", false);
    juce::FileOutputStream fos(file);
    if (!fos.openedOk()) return {};
    fos.setPosition(0);
    fos.truncate();
    mf.writeTo(fos);
    return file;
}

juce::AudioProcessorEditor* OpenAN1xProcessor::createEditor() {
    return new OpenAN1xEditor(*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new OpenAN1xProcessor();
}
