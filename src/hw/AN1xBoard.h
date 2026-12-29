/* SPDX-License-Identifier: MPL-2.0 */
#pragma once

#include "H83002.h"
#include "Vop3Dsp.h"
#include "MdspEffects.h"
#include "AN1xLcd.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <numeric>
#include <string>
#include <vector>

namespace openan1x {

// Routes MIDI notes across up to 3 stacked 10-voice AN1x boards (30 voices total),
// tracking per-(channel, note) board ownership and sustain pedal hold state.
class BoardVoiceRouter {
public:
    static constexpr int kMaxBoards = 3;
    static constexpr int kVoicesPerBoard = 10;
    static constexpr int kTotalVoices = kMaxBoards * kVoicesPerBoard;
    static constexpr int kChannels = 16;
    static constexpr int kNotes = 128;

    struct NoteOnRoute {
        int board = 0;
        int releaseBoard = -1;
    };

    BoardVoiceRouter() noexcept { clearAll(); }

    void clearAll() noexcept {
        std::for_each(owner_.begin(), owner_.end(), [](auto& ch) noexcept { ch.fill(-1); });
        std::for_each(keyDown_.begin(), keyDown_.end(), [](auto& ch) noexcept { ch.fill(false); });
        std::for_each(sustained_.begin(), sustained_.end(), [](auto& ch) noexcept { ch.fill(false); });
        sustainDown_.fill(false);
        activeCount_.fill(0);
        nextBoard_ = 0;
    }

    void clearChannel(int ch) noexcept {
        const size_t c = static_cast<size_t>(ch & 15);
        sustainDown_[c] = false;
        size_t note = 0;
        std::for_each(owner_[c].begin(), owner_[c].end(), [&](int8_t& prev) noexcept {
            if (prev >= 0 && prev < kMaxBoards && activeCount_[static_cast<size_t>(prev)] > 0)
                --activeCount_[static_cast<size_t>(prev)];
            prev = -1;
            keyDown_[c][note] = false;
            sustained_[c][note] = false;
            ++note;
        });
    }

    NoteOnRoute allocateNoteOn(int ch, int note, bool multiBoard, bool primaryOnly) noexcept {
        const size_t c = static_cast<size_t>(ch & 15);
        const size_t n = static_cast<size_t>(note & 127);
        const int prev = owner_[c][n];

        if (!multiBoard || primaryOnly) {
            NoteOnRoute route{ 0, -1 };
            if (prev > 0 && prev < kMaxBoards) {
                route.releaseBoard = prev;
                if (activeCount_[static_cast<size_t>(prev)] > 0)
                    --activeCount_[static_cast<size_t>(prev)];
                owner_[c][n] = -1;
            }
            if (owner_[c][n] != 0) {
                owner_[c][n] = 0;
                ++activeCount_[0];
            }
            keyDown_[c][n] = true;
            sustained_[c][n] = false;
            return route;
        }

        if (prev >= 0 && prev < kMaxBoards) {
            keyDown_[c][n] = true;
            sustained_[c][n] = false;
            return { prev, -1 };
        }

        // Pick the least-busy board, breaking ties by round-robin so release tails spread evenly.
        const std::array<int, kMaxBoards> order = {
            nextBoard_,
            (nextBoard_ + 1) % kMaxBoards,
            (nextBoard_ + 2) % kMaxBoards
        };
        const int chosen = *std::min_element(order.begin(), order.end(), [this](int a, int b) noexcept {
            return activeCount_[static_cast<size_t>(a)] < activeCount_[static_cast<size_t>(b)];
        });
        nextBoard_ = (chosen + 1) % kMaxBoards;
        owner_[c][n] = static_cast<int8_t>(chosen);
        keyDown_[c][n] = true;
        sustained_[c][n] = false;
        ++activeCount_[static_cast<size_t>(chosen)];
        return { chosen, -1 };
    }

    int routeNoteOff(int ch, int note) noexcept {
        const size_t c = static_cast<size_t>(ch & 15);
        const size_t n = static_cast<size_t>(note & 127);
        const int prev = owner_[c][n];
        if (prev < 0 || prev >= kMaxBoards) return -1;

        keyDown_[c][n] = false;
        if (sustainDown_[c]) {
            sustained_[c][n] = true;
            return prev;
        }
        owner_[c][n] = -1;
        sustained_[c][n] = false;
        if (activeCount_[static_cast<size_t>(prev)] > 0)
            --activeCount_[static_cast<size_t>(prev)];
        return prev;
    }

    void setSustainPedal(int ch, bool down) noexcept {
        const size_t c = static_cast<size_t>(ch & 15);
        sustainDown_[c] = down;
        if (down) return;

        size_t note = 0;
        std::for_each(sustained_[c].begin(), sustained_[c].end(), [&](bool& heldByPedal) noexcept {
            if (heldByPedal && !keyDown_[c][note]) {
                const int prev = owner_[c][note];
                if (prev >= 0 && prev < kMaxBoards && activeCount_[static_cast<size_t>(prev)] > 0)
                    --activeCount_[static_cast<size_t>(prev)];
                owner_[c][note] = -1;
            }
            heldByPedal = false;
            ++note;
        });
    }

    int boardActiveNotes(int boardIdx) const noexcept {
        if (boardIdx < 0 || boardIdx >= kMaxBoards) return 0;
        return activeCount_[static_cast<size_t>(boardIdx)];
    }

    int totalActiveNotes() const noexcept {
        return std::accumulate(activeCount_.begin(), activeCount_.end(), 0);
    }

    int noteOwner(int ch, int note) const noexcept {
        return owner_[static_cast<size_t>(ch & 15)][static_cast<size_t>(note & 127)];
    }

    bool isSustainDown(int ch) const noexcept {
        return sustainDown_[static_cast<size_t>(ch & 15)];
    }

    void clearExtraBoards() noexcept {
        size_t ch = 0;
        std::for_each(owner_.begin(), owner_.end(), [&](auto& row) noexcept {
            size_t note = 0;
            std::for_each(row.begin(), row.end(), [&](int8_t& prev) noexcept {
                if (prev > 0 && prev < kMaxBoards) {
                    prev = -1;
                    keyDown_[ch][note] = false;
                    sustained_[ch][note] = false;
                }
                ++note;
            });
            ++ch;
        });
        std::fill(activeCount_.begin() + 1, activeCount_.end(), 0);
        nextBoard_ = 0;
    }

private:
    std::array<std::array<int8_t, kNotes>, kChannels> owner_{};
    std::array<std::array<bool, kNotes>, kChannels> keyDown_{};
    std::array<std::array<bool, kNotes>, kChannels> sustained_{};
    std::array<bool, kChannels> sustainDown_{};
    std::array<int, kMaxBoards> activeCount_{};
    int nextBoard_ = 0;
};

// Complete AN1x DM-Board & Panel Hardware Emulator:
//   - Hitachi HD6413002 (H8/3002) @ 16.000 MHz
//   - 1 MB OS & Preset ROM (0x000000..0x0FFFFF)
//   - 256 KB Battery-Backed SRAM (0x200000..0x23FFFF)
//   - Dual YSS236-F ("VOP3") Synthesis DSPs (0x440000 & 0x480000) @ 48 kHz
//   - YSS233-F ("MDSP") Stereo Multi-Effects DSP (0x400000) @ 48 kHz
//   - Bit-banged HD44780 Custom 15-Char + Icon LCD
//   - 8x8 Front-Panel Switch Matrix (0x680000), LED Matrix (0x23C945), 16-ch 10-bit ADC
class AN1xBoard : public H8Bus {
public:
    static constexpr size_t kRomSize     = 1024 * 1024; // 1 MiB
    static constexpr size_t kSramSize    = 256 * 1024;  // 256 KiB
    static constexpr size_t kFactoryVoicesRomOffset = 0x06CDA0u;
    static constexpr size_t kVoiceSramSize          = 0x0496u;
    static constexpr size_t kVoicesRegionBytes      = 128u * kVoiceSramSize;
    // AN1x master DSP crystal = 22.5792 MHz / 512 steps = 44,100 Hz
    static constexpr double kInternalSr  = 44100.0;
    static constexpr double kCpuPerSamp  = H83002::kClockHz / kInternalSr; // 362.8118...

    AN1xBoard();
    AN1xBoard(const AN1xBoard&) = delete;
    AN1xBoard& operator=(const AN1xBoard&) = delete;

    // Load 1 MB AN1x ROM (auto-detects raw big-endian vs 16-bit byte-swapped EPROM dump).
    // Also reconstructs the VOP3 1 Mbit Table Mask ROM from 0x0E496C.
    bool loadRom(const uint8_t* data, size_t size);
    bool isRomLoaded() const { return romLoaded_; }
    const std::vector<uint8_t>& getRom() const noexcept { return rom_; }
    void cloneFrom(const AN1xBoard& src);
    bool hasPendingMidiRx() const noexcept { return cpu_.hasPendingSci1Rx(); }
    bool noteRequiresPrimaryBoard(int note) const noexcept;
    bool hasFxTailEnabled() const noexcept;

    // Cold boot (optional: hold diagnostic keys at power-on)
    void reset(bool preserveNvram = false);
    // Restore all 128 factory voices & patterns from ROM into SRAM and reboot
    void factoryReset();

    // Run until AN1x OS finishes boot and reaches main Voice Play screen (or maxSamples)
    void bootToReady(int maxSamples = 288000);

    // Real-time audio rendering at host sample rate (resamples cleanly from native 48 kHz)
    void setHostSampleRate(double sr);
    void renderAudio(float* outL, float* outR, int numSamples);

    // Step exactly one native 48 kHz sample (333.33 H8 cycles + Dual VOP3 + MDSP)
    void stepSample48k(float& outL, float& outR);

    // Hardware MIDI Input (goes straight into H8/3002 SCI1 UART @ 31,250 bps)
    void sendMidiByte(uint8_t b);
    void sendMidiMessage(const uint8_t* data, size_t len);
    bool popMidiOutByte(uint8_t& out) noexcept;
    std::vector<uint8_t> drainMidiOut();

    // Live Edit Buffer SRAM slice (0x029100..0x02994F: Common + Free EG + Ctrl Matrix + Scene 1 + Scene 2 + Step Seq)
    static constexpr size_t kEditBufOffset = 0x029100u;
    static constexpr size_t kEditBufSize   = 0x0850u;
    static constexpr size_t kScene1Offset  = 0x0297AEu;
    static constexpr size_t kScene2Offset  = 0x029822u;
    static constexpr size_t kSceneSize     = 0x0074u;
    static constexpr size_t kStepSeqOffset = 0x0298FCu;
    static constexpr size_t kStepSeqSize   = 0x0046u;

    std::array<uint8_t, kEditBufSize> captureEditBuffer() const noexcept;
    void restoreEditBuffer(const std::array<uint8_t, kEditBufSize>& buf) noexcept;
    void copyScene1To2() noexcept;
    void swapScenes() noexcept;

    // Exact AN1x Front-Panel Switch IDs mapped to hardware (Port 6 col, 0x680000 bit)
    enum class SwitchId : uint8_t {
        Scene1, Scene2,
        PtLfo, SyncFm, Vco1, Vco2, MixVcf, Vcf, Vca, Assign,
        Knob1, Knob2, Knob3, Knob4, Knob5, Knob6, Knob7, Knob8,
        Ten0, Ten1, Ten2, Ten3, Ten4, Ten5, Ten6, Ten7, Ten8, Ten9,
        PgDec, PgInc,
        Store, Layer, Portamento, ArpSeq,
        Rota1, Rota2, Rota3, Rota4, Rota5, Rota6,
        ParamUp1, ParamUp2, ParamUp3, ParamUp4, ParamUp5, ParamUp6, ParamUp7, ParamUp8, ParamUp9, ParamUp10,
        ParamDown1, ParamDown2, ParamDown3, ParamDown4, ParamDown5,
        ParamDown6, ParamDown7, ParamDown8, ParamDown9, ParamDown10
    };

    // Exact AN1x Front-Panel LEDs decoded from firmware RAM 0x23C945..0x23C94C
    enum class LedId : uint8_t {
        Scene1, Scene2,
        PtLfo, SyncFm, Vco1, Vco2, MixVcf, Vcf, Vca, Assign
    };

    // Exact 16-channel AN1x 10-bit ADC assignments (Port B bit 3 mux + H8 AN0..AN7)
    enum class AdcChannel : uint8_t {
        RibbonZ    = 0,  // CC 12 (0 = untouched)
        RibbonX    = 1,  // CC 13 (1023 = untouched, 890..0 = left..right)
        Aftertouch = 2,  // Channel pressure (0..1023)
        Battery    = 3,  // Lithium backup cell (~634 = 3.10 V)
        FootVolume = 4,  // CC 7 (1023 = full open)
        FootCtrl   = 5,  // CC 4
        PitchBend  = 6,  // 512 = center
        ModWheel   = 7,  // CC 1 (0..1023)
        Knob8      = 8,  // Front-panel Knob 8
        Knob7      = 9,  // Front-panel Knob 7
        Knob6      = 10, // Front-panel Knob 6
        Knob5      = 11, // Front-panel Knob 5
        Knob1      = 12, // Front-panel Knob 1
        Knob2      = 13, // Front-panel Knob 2
        Knob3      = 14, // Front-panel Knob 3
        Knob4      = 15, // Front-panel Knob 4
    };

    // Front Panel Switch Matrix (64 switches across 8 columns x 8 bits)
    void setSwitch(int col, int bit, bool pressed);
    void setPanelSwitch(SwitchId sw, bool pressed);
    void setRotaryPosition(int pos0to5);
    int  getRotaryPosition() const;
    void clearAllSwitches();
    // Cold boot into the built-in AN1x Factory Diagnostic Test Mode (holds Ten0 + PgDec + PgInc)
    void bootDiagnosticMode();

    // 16-channel 10-bit A/D inputs (knobs, wheels, ribbon X/Z, pedals, battery)
    void     setAdcChannel(int ch0to15, uint16_t val10Bit);
    uint16_t getAdcChannel(int ch0to15) const { return adcValues_[size_t(ch0to15 & 15)]; }
    void     setKnob(int knob0to7, float norm0to1);
    void     setPitchBend(float normMinus1ToPlus1);
    void     setModWheel(float norm0to1);
    void     setRibbon(float x0to1, float z0to1, bool touched);

    // Live hardware state inspection for UI & tests
    std::string getLcdText() const { return lcd_.getText(); }
    const AN1xLcd& getLcd() const { return lcd_; }
    const H83002&  getCpu() const { return cpu_; }
    H83002&        getCpuMutable() { return cpu_; }
    const Vop3Dsp& getVop3(int idx) const { return vop3_[idx & 1]; }
    Vop3Dsp&       getVop3Mutable(int idx) { return vop3_[idx & 1]; }
    const MdspEffects& getMdsp() const { return mdsp_; }
    MdspEffects&       getMdspMutable() { return mdsp_; }

    uint8_t readSram(uint32_t offset) const { return sram_[offset & (kSramSize - 1)]; }
    void    writeSram(uint32_t offset, uint8_t val) {
        const uint32_t off = offset & (kSramSize - 1);
        sram_[off] = val;
        if (off < kVoicesRegionBytes) ++sramVoiceWriteGen_;
    }
    const std::vector<uint8_t>& getSram() const { return sram_; }
    void    loadSram(const uint8_t* data, size_t len);
    uint64_t getVoiceRegionWriteCount() const noexcept {
        return sramVoiceWriteGen_ + cpu_.getFastRamWatchWriteCount();
    }

    // Read live LED matrix state directly from AN1x firmware RAM (0x23C945..0x23C94C)
    uint8_t getLedByte(int col) const { return sram_[0x3C945u + (col & 7)]; }
    bool    isLedLit(LedId led) const;

    // Live per-voice VCA activity level (0..1) for Voices 0..4 (VOP3 #1) and 5..9 (VOP3 #2)
    float   getVoiceLevel(int voice0to9) const { return voiceLevels_[size_t(std::clamp(voice0to9, 0, 9))]; }

    // Copy most recent mono-summed VOP3+MDSP output samples for live visor oscilloscope
    static constexpr int kScopeSize = 256;
    void    copyScopeSamples(float* out, int count) const;

    // Read active voice number & patch names directly from AN1x SRAM
    int         getCurrentVoiceNumber() const;
    std::string getCurrentVoiceName() const;
    std::string getVoiceName(int voice0to127) const;
    std::string getFactoryVoiceName(int voice0to127) const;
    bool        readFactoryVoice(int voice0to127, uint8_t* out1174) const;
    uint8_t     getDualVop3Flag() const { return sram_[0x3CBC3u]; }

    // Audio gain / diagnostics
    void  setMasterGain(float g) { masterGain_ = g; }
    float getMasterGain() const { return masterGain_; }
    void  setEffectsEnabled(bool en) { fxEnabled_ = en; }
    bool  getEffectsEnabled() const { return fxEnabled_; }
    float getPeakL() const { return peakL_; }
    float getPeakR() const { return peakR_; }
    void  decayMeters();

    // H8Bus implementation
    uint8_t  read8(uint32_t addr) override;
    void     write8(uint32_t addr, uint8_t val) override;
    uint16_t read16(uint32_t addr) override;
    void     write16(uint32_t addr, uint16_t val) override;
    uint8_t  onPortRead(uint8_t sfrOffset, uint8_t latchedOut, uint8_t ddr) override;
    void     onPortWrite(uint8_t sfrOffset, uint8_t val, uint8_t prevVal) override;
    uint16_t onAdcSample(int channel) override;
    void     onSci1TxByte(uint8_t byte) override;
    bool     isIrq4Asserted() const override;

private:
    std::vector<uint8_t> rom_;
    std::vector<uint8_t> sram_;
    bool romLoaded_ = false;

    H83002      cpu_;
    Vop3Dsp     vop3_[2];
    MdspEffects mdsp_;
    AN1xLcd     lcd_;

    std::array<uint8_t, 8>   switchMatrix_{};
    uint8_t                  switchCol_ = 0;
    uint8_t                  adcMuxSel_ = 0;
    std::array<uint16_t, 16> adcValues_{};
    static constexpr size_t kMidiOutCap = 8192;
    std::array<uint8_t, kMidiOutCap> midiOutRing_{};
    size_t midiOutHead_ = 0;
    size_t midiOutTail_ = 0;

    double cpuCycleAccum_ = 0.0;
    double hostSr_        = 48000.0;
    double resamplePhase_ = 0.0;
    float  histL_[4] = {};
    float  histR_[4] = {};
    struct Bq2 {
        float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
        void reset() { z1 = z2 = 0.0f; }
        void setLp(double fc, double sr, double q) {
            double w = 6.28318530717958647692 * std::clamp(fc, 100.0, sr * 0.45) / sr;
            double cw = std::cos(w), sw = std::sin(w), al = sw / (2.0 * q), ia = 1.0 / (1.0 + al);
            b0 = float((1.0 - cw) * 0.5 * ia); b1 = float((1.0 - cw) * ia); b2 = b0;
            a1 = float(-2.0 * cw * ia); a2 = float((1.0 - al) * ia);
        }
        inline float process(float x) {
            float y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            if (z1 > -1e-20f && z1 < 1e-20f) z1 = 0.0f;
            if (z2 > -1e-20f && z2 < 1e-20f) z2 = 0.0f;
            return y;
        }
    };
    Bq2    reconL_[2]{};
    Bq2    reconR_[2]{};
    bool   reconActive_ = false;
    float  masterGain_ = 1.0f;
    float  masterGainCur_ = -1.0f;
    float  masterGainTarget_ = 1.0f;
    float  masterGainStep_ = 0.0f;
    int    masterGainLeft_ = 0;
    bool   fxEnabled_  = true;
    float  peakL_ = 0.0f, peakR_ = 0.0f;
    float  dcX1L_ = 0.0f, dcY1L_ = 0.0f, dcX1R_ = 0.0f, dcY1R_ = 0.0f;
    std::array<float, 10> voiceLevels_{};
    std::array<float, kScopeSize> scopeRing_{};
    int    scopeWriteIdx_ = 0;
    int    fxSyncCounter_ = 0;
    uint64_t sramVoiceWriteGen_ = 1;

    void syncEffectsFromSram();
};

} // namespace openan1x
