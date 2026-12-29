/* SPDX-License-Identifier: MPL-2.0 */
#include "AN1xBoard.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace openan1x {

AN1xBoard::AN1xBoard()
    : rom_(kRomSize, 0xFF),
      sram_(kSramSize, 0x00),
      cpu_(*this) {
    cpu_.setFastMemory(rom_.data(), uint32_t(kRomSize), sram_.data(), 0x200000u, uint32_t(kSramSize), uint32_t(kVoicesRegionBytes));
    // Initialize authentic 10-bit ADC resting states (verified against AN1x ROM 0x001B92..0x003394)
    adcValues_.fill(512);
    adcValues_[int(AdcChannel::RibbonZ)]    = 0;    // Ribbon untouched
    adcValues_[int(AdcChannel::RibbonX)]    = 1023; // Open-circuit pull-up (0xFF in 0x00A92C = untouched)
    adcValues_[int(AdcChannel::Aftertouch)] = 0;    // No channel pressure
    adcValues_[int(AdcChannel::Battery)]    = 634;  // ~3.10 V lithium cell
    adcValues_[int(AdcChannel::FootVolume)] = 1023; // Foot Volume full open
    adcValues_[int(AdcChannel::FootCtrl)]   = 0;    // Foot Controller off
    adcValues_[int(AdcChannel::PitchBend)]  = 512;  // Pitch Bend center
    adcValues_[int(AdcChannel::ModWheel)]   = 0;    // Mod Wheel minimum
}

bool AN1xBoard::loadRom(const uint8_t* data, size_t size) {
    if (!data || size != kRomSize) {
        return false;
    }

    // Check reset vector (bytes 0..3):
    // Big-endian AN1x v1.04:  00 00 09 D8
    // 16-bit byte-swapped:    00 00 D8 09
    uint32_t beVec = (uint32_t(data[0]) << 24) | (uint32_t(data[1]) << 16) |
                     (uint32_t(data[2]) << 8)  | uint32_t(data[3]);
    uint32_t swVec = (uint32_t(data[1]) << 24) | (uint32_t(data[0]) << 16) |
                     (uint32_t(data[3]) << 8)  | uint32_t(data[2]);

    bool needsSwap = false;
    if (beVec >= 0x000100u && beVec < 0x004000u && (beVec & 1u) == 0) {
        needsSwap = false;
    } else if (swVec >= 0x000100u && swVec < 0x004000u && (swVec & 1u) == 0) {
        needsSwap = true;
    } else {
        return false;
    }

    if (needsSwap) {
        for (size_t i = 0; i < kRomSize; i += 2) {
            rom_[i]     = data[i + 1];
            rom_[i + 1] = data[i];
        }
    } else {
        std::memcpy(rom_.data(), data, kRomSize);
    }

    // Reconstruct the AN1x 1 Mbit VOP3 Table Mask ROM once and share across all VOP3 chips
    auto maskRom = Vop3Dsp::buildAn1xMaskRom(rom_.data(), rom_.size());
    vop3_[0].setMaskRom(maskRom);
    vop3_[1].setMaskRom(std::move(maskRom));

    romLoaded_ = true;
    reset(false);
    return true;
}

void AN1xBoard::reset(bool preserveNvram) {
    if (!preserveNvram) {
        ++sramVoiceWriteGen_;
        std::fill(sram_.begin(), sram_.end(), 0);
        // Populate battery-backed SRAM identically to AN1x Factory Set (ROM 0x00B9E6 + 0x00BC7A):
        //   0x200000..0x224AFF: 128 Factory Voices (128 * 0x0496 from ROM 0x06CDA0)
        //   0x224B00..0x226DFF: 128 Factory Patterns (128 * 0x0046 from ROM 0x0918A0)
        //   0x226E00..0x2290FF: 128 User Pattern slots (each 0x46 from ROM 0x09AF90)
        //   0x229100..0x229467: Edit Buffer Common + FreeEG (from Voice 0 +0x000)
        //   0x2297AE..0x229821: Edit Buffer Scene 1 (from Voice 0 +0x368)
        //   0x229822..0x229895: Edit Buffer Scene 2 (from Voice 0 +0x3DC)
        //   0x2298FC..0x229941: Edit Buffer StepSeq (from Voice 0 +0x450)
        //   0x2298DA / 0x22AEF8: System Setup (0x1E bytes from ROM 0x09B130)
        //   0x2298F6 = 0x5A (valid NVRAM marker)
        if (romLoaded_ && rom_.size() >= 0x09B150u) {
            constexpr size_t kVoicesRomOff = kFactoryVoicesRomOffset;
            constexpr size_t kVoicesLen    = 128u * kVoiceSramSize; // 0x24B00
            constexpr size_t kPatsRomOff   = 0x0918A0u;
            constexpr size_t kPatsLen      = 128u * 0x0046u; // 0x02300
            std::memcpy(sram_.data() + 0x000000u, rom_.data() + kVoicesRomOff, kVoicesLen);
            std::memcpy(sram_.data() + 0x024B00u, rom_.data() + kPatsRomOff,   kPatsLen);
            for (size_t i = 0; i < 128u; ++i) {
                std::memcpy(sram_.data() + 0x026E00u + i * 0x0046u, rom_.data() + 0x09AF90u, 0x0046u);
            }
            const uint8_t* v0 = sram_.data();
            std::memcpy(sram_.data() + 0x029100u, v0 + 0x0000u, 0x0368u);
            std::memcpy(sram_.data() + 0x0297AEu, v0 + 0x0368u, 0x0074u);
            std::memcpy(sram_.data() + 0x029822u, v0 + 0x03DCu, 0x0074u);
            std::memcpy(sram_.data() + 0x0298FCu, v0 + 0x0450u, 0x0046u);
            std::memcpy(sram_.data() + 0x0298DAu, rom_.data() + 0x09B130u, 0x001Eu);
            std::memcpy(sram_.data() + 0x02AEF8u, rom_.data() + 0x09B130u, 0x001Eu);
            sram_[0x0298F6u] = 0x5Au;
            sram_[0x02B6E5u] = 0x00u; // Voice 001 (Relaxx)
        }
    }
    lcd_.reset();
    vop3_[0].reset(true); // keep reconstructed AN1x Table Mask ROM
    vop3_[1].reset(true);
    mdsp_.reset();
    switchMatrix_.fill(0);
    switchCol_ = 0;
    adcMuxSel_ = 0;
    midiOutHead_ = 0;
    midiOutTail_ = 0;
    cpuCycleAccum_ = 0.0;
    resamplePhase_ = 0.0;
    std::memset(histL_, 0, sizeof(histL_));
    std::memset(histR_, 0, sizeof(histR_));
    for (int i = 0; i < 2; ++i) { reconL_[i].reset(); reconR_[i].reset(); }
    peakL_ = peakR_ = 0.0f;
    dcX1L_ = dcY1L_ = dcX1R_ = dcY1R_ = 0.0f;
    voiceLevels_.fill(0.0f);
    scopeRing_.fill(0.0f);
    scopeWriteIdx_ = 0;
    fxSyncCounter_ = 0;
    if (romLoaded_) {
        cpu_.reset();
    }
    masterGainCur_ = -1.0f;
    masterGainLeft_ = 0;
}

void AN1xBoard::factoryReset() {
    reset(false);
}

void AN1xBoard::bootToReady(int maxSamples) {
    if (!romLoaded_) return;
    float l = 0.0f, r = 0.0f;
    for (int i = 0; i < maxSamples; ++i) {
        stepSample48k(l, r);
    }
}

void AN1xBoard::setHostSampleRate(double sr) {
    hostSr_ = (sr >= 8000.0 && sr <= 384000.0) ? sr : 48000.0;
    resamplePhase_ = 0.0;
    reconActive_ = (hostSr_ < kInternalSr - 1.0);
    if (reconActive_) {
        double fc = std::min(hostSr_ * 0.43, kInternalSr * 0.45);
        reconL_[0].setLp(fc, kInternalSr, 0.54119610);
        reconL_[1].setLp(fc, kInternalSr, 1.30656296);
        reconR_[0].setLp(fc, kInternalSr, 0.54119610);
        reconR_[1].setLp(fc, kInternalSr, 1.30656296);
    }
    for (int i = 0; i < 2; ++i) { reconL_[i].reset(); reconR_[i].reset(); }
}

void AN1xBoard::sendMidiByte(uint8_t b) {
    cpu_.pushSci1RxByte(b);
}

void AN1xBoard::sendMidiMessage(const uint8_t* data, size_t len) {
    for (size_t i = 0; i < len; ++i) {
        cpu_.pushSci1RxByte(data[i]);
    }
}

bool AN1xBoard::popMidiOutByte(uint8_t& out) noexcept {
    if (midiOutHead_ == midiOutTail_) return false;
    out = midiOutRing_[midiOutTail_];
    midiOutTail_ = (midiOutTail_ + 1) & (kMidiOutCap - 1);
    return true;
}

std::vector<uint8_t> AN1xBoard::drainMidiOut() {
    std::vector<uint8_t> out;
    uint8_t b = 0;
    while (popMidiOutByte(b)) out.push_back(b);
    return out;
}

std::array<uint8_t, AN1xBoard::kEditBufSize> AN1xBoard::captureEditBuffer() const noexcept {
    std::array<uint8_t, kEditBufSize> buf{};
    if (sram_.size() >= kEditBufOffset + kEditBufSize)
        std::memcpy(buf.data(), sram_.data() + kEditBufOffset, kEditBufSize);
    return buf;
}

void AN1xBoard::restoreEditBuffer(const std::array<uint8_t, kEditBufSize>& buf) noexcept {
    if (sram_.size() >= kEditBufOffset + kEditBufSize)
        std::memcpy(sram_.data() + kEditBufOffset, buf.data(), kEditBufSize);
}

void AN1xBoard::copyScene1To2() noexcept {
    if (sram_.size() >= kScene2Offset + kSceneSize)
        std::memcpy(sram_.data() + kScene2Offset, sram_.data() + kScene1Offset, kSceneSize);
}

void AN1xBoard::swapScenes() noexcept {
    if (sram_.size() >= kScene2Offset + kSceneSize)
        std::swap_ranges(sram_.data() + kScene1Offset,
                         sram_.data() + kScene1Offset + kSceneSize,
                         sram_.data() + kScene2Offset);
}

void AN1xBoard::setSwitch(int col, int bit, bool pressed) {
    if (col < 0 || col >= 8 || bit < 0 || bit >= 8) return;
    if (pressed) switchMatrix_[size_t(col)] |= uint8_t(1u << bit);
    else         switchMatrix_[size_t(col)] &= uint8_t(~(1u << bit));
}

void AN1xBoard::setPanelSwitch(SwitchId sw, bool pressed) {
    int col = -1, bit = -1;
    switch (sw) {
        case SwitchId::Scene1:     col = 1; bit = 3; break;
        case SwitchId::Scene2:     col = 1; bit = 2; break;
        case SwitchId::PtLfo:      col = 2; bit = 0; break;
        case SwitchId::SyncFm:     col = 6; bit = 0; break;
        case SwitchId::Vco1:       col = 4; bit = 0; break;
        case SwitchId::Vco2:       col = 0; bit = 0; break;
        case SwitchId::MixVcf:     col = 2; bit = 1; break;
        case SwitchId::Vcf:        col = 6; bit = 1; break;
        case SwitchId::Vca:        col = 4; bit = 1; break;
        case SwitchId::Assign:     col = 0; bit = 1; break;
        case SwitchId::Knob1:      col = 0; bit = 2; break;
        case SwitchId::Knob2:      col = 4; bit = 2; break;
        case SwitchId::Knob3:      col = 2; bit = 2; break;
        case SwitchId::Knob4:      col = 6; bit = 2; break;
        case SwitchId::Knob5:      col = 6; bit = 3; break;
        case SwitchId::Knob6:      col = 2; bit = 3; break;
        case SwitchId::Knob7:      col = 4; bit = 3; break;
        case SwitchId::Knob8:      col = 0; bit = 3; break;
        case SwitchId::Ten0:       col = 3; bit = 3; break;
        case SwitchId::Ten1:       col = 3; bit = 2; break;
        case SwitchId::Ten2:       col = 3; bit = 6; break;
        case SwitchId::Ten3:       col = 5; bit = 2; break;
        case SwitchId::Ten4:       col = 3; bit = 1; break;
        case SwitchId::Ten5:       col = 3; bit = 5; break;
        case SwitchId::Ten6:       col = 5; bit = 1; break;
        case SwitchId::Ten7:       col = 3; bit = 0; break;
        case SwitchId::Ten8:       col = 3; bit = 4; break;
        case SwitchId::Ten9:       col = 5; bit = 0; break;
        case SwitchId::PgDec:      col = 3; bit = 7; break;
        case SwitchId::PgInc:      col = 5; bit = 3; break;
        case SwitchId::Store:      col = 5; bit = 6; break;
        case SwitchId::Layer:      col = 5; bit = 5; break;
        case SwitchId::Portamento: col = 5; bit = 4; break;
        case SwitchId::ArpSeq:     col = 5; bit = 7; break;
        case SwitchId::Rota1:      col = 7; bit = 3; break;
        case SwitchId::Rota2:      col = 7; bit = 4; break;
        case SwitchId::Rota3:      col = 7; bit = 5; break;
        case SwitchId::Rota4:      col = 7; bit = 6; break;
        case SwitchId::Rota5:      col = 7; bit = 7; break;
        case SwitchId::Rota6:      col = 7; bit = 2; break;
        case SwitchId::ParamUp1:   col = 1; bit = 4; break;
        case SwitchId::ParamUp2:   col = 6; bit = 4; break;
        case SwitchId::ParamUp3:   col = 2; bit = 4; break;
        case SwitchId::ParamUp4:   col = 4; bit = 4; break;
        case SwitchId::ParamUp5:   col = 0; bit = 4; break;
        case SwitchId::ParamUp6:   col = 1; bit = 5; break;
        case SwitchId::ParamUp7:   col = 6; bit = 5; break;
        case SwitchId::ParamUp8:   col = 2; bit = 5; break;
        case SwitchId::ParamUp9:   col = 4; bit = 5; break;
        case SwitchId::ParamUp10:  col = 0; bit = 5; break;
        case SwitchId::ParamDown1: col = 1; bit = 6; break;
        case SwitchId::ParamDown2: col = 6; bit = 6; break;
        case SwitchId::ParamDown3: col = 2; bit = 6; break;
        case SwitchId::ParamDown4: col = 4; bit = 6; break;
        case SwitchId::ParamDown5: col = 0; bit = 6; break;
        case SwitchId::ParamDown6: col = 1; bit = 7; break;
        case SwitchId::ParamDown7: col = 6; bit = 7; break;
        case SwitchId::ParamDown8: col = 2; bit = 7; break;
        case SwitchId::ParamDown9: col = 4; bit = 7; break;
        case SwitchId::ParamDown10: col = 0; bit = 7; break;
    }
    if (col >= 0 && bit >= 0) setSwitch(col, bit, pressed);
}

void AN1xBoard::setRotaryPosition(int pos0to5) {
    // Physical 6-position wafer switch on col 7 bits 2..7: break-before-make, holds selected contact closed
    static constexpr SwitchId kRota[6] = {
        SwitchId::Rota1, SwitchId::Rota2, SwitchId::Rota3,
        SwitchId::Rota4, SwitchId::Rota5, SwitchId::Rota6
    };
    const int clamped = std::clamp(pos0to5, 0, 5);
    for (int i = 0; i < 6; ++i) {
        setPanelSwitch(kRota[size_t(i)], i == clamped);
    }
}

int AN1xBoard::getRotaryPosition() const {
    static constexpr uint8_t kRotaBits[6] = { 3, 4, 5, 6, 7, 2 };
    const uint8_t col7 = switchMatrix_[7];
    for (int i = 0; i < 6; ++i) {
        if ((col7 & uint8_t(1u << kRotaBits[size_t(i)])) != 0) return i;
    }
    return -1;
}

void AN1xBoard::clearAllSwitches() {
    switchMatrix_.fill(0);
}

void AN1xBoard::bootDiagnosticMode() {
    if (!romLoaded_) return;
    reset(true);
    // Hold authentic AN1x Factory Test Mode combo (Ten 0 + PgDec + PgInc) through boot check @0x00E838
    setPanelSwitch(SwitchId::Ten0, true);
    setPanelSwitch(SwitchId::PgDec, true);
    setPanelSwitch(SwitchId::PgInc, true);
    float l = 0.0f, r = 0.0f;
    bool entered = false;
    for (int i = 0; i < 240000; ++i) {
        stepSample48k(l, r);
        if (!entered && (i % 512 == 0) && i > 130000) {
            std::string txt = lcd_.getText();
            if (txt.find("Test") != std::string::npos || txt.find("TEST") != std::string::npos ||
                txt.find(";") != std::string::npos || txt.find("1.04") != std::string::npos) {
                clearAllSwitches();
                entered = true;
                for (int j = 0; j < 8000; ++j) stepSample48k(l, r);
                break;
            }
        }
    }
    clearAllSwitches();
}

void AN1xBoard::setAdcChannel(int ch0to15, uint16_t val10Bit) {
    adcValues_[size_t(ch0to15 & 15)] = uint16_t(val10Bit & 0x3FFu);
}

void AN1xBoard::setKnob(int knob0to7, float norm0to1) {
    static constexpr AdcChannel kKnobMap[8] = {
        AdcChannel::Knob1, AdcChannel::Knob2, AdcChannel::Knob3, AdcChannel::Knob4,
        AdcChannel::Knob5, AdcChannel::Knob6, AdcChannel::Knob7, AdcChannel::Knob8
    };
    int k = std::clamp(knob0to7, 0, 7);
    float n = std::clamp(norm0to1, 0.0f, 1.0f);
    setAdcChannel(int(kKnobMap[k]), uint16_t(std::lround(n * 1023.0f)));
}

void AN1xBoard::setPitchBend(float normMinus1ToPlus1) {
    float n = std::clamp(normMinus1ToPlus1, -1.0f, 1.0f);
    setAdcChannel(int(AdcChannel::PitchBend), uint16_t(std::lround((n * 0.5f + 0.5f) * 1023.0f)));
}

void AN1xBoard::setModWheel(float norm0to1) {
    float n = std::clamp(norm0to1, 0.0f, 1.0f);
    setAdcChannel(int(AdcChannel::ModWheel), uint16_t(std::lround(n * 1023.0f)));
}

void AN1xBoard::setRibbon(float x0to1, float z0to1, bool touched) {
    if (!touched) {
        setAdcChannel(int(AdcChannel::RibbonX), 1023);
        setAdcChannel(int(AdcChannel::RibbonZ), 0);
        return;
    }
    float x = std::clamp(x0to1, 0.0f, 1.0f);
    float z = std::clamp(z0to1, 0.0f, 1.0f);
    // Ribbon X is inverted in 0x00A92C (860 = left, 16 = right; >900 = untouched)
    setAdcChannel(int(AdcChannel::RibbonX), uint16_t(std::lround((1.0f - x) * 844.0f + 16.0f)));
    setAdcChannel(int(AdcChannel::RibbonZ), uint16_t(std::lround(z * 1023.0f)));
}

bool AN1xBoard::isLedLit(LedId led) const {
    // Active-low bit map decoded from ROM 0x09B349 (0x23C945..0x23C949)
    switch (led) {
        case LedId::Scene1: return (getLedByte(4) & 0x10u) == 0;
        case LedId::Scene2: return (getLedByte(4) & 0x01u) == 0;
        case LedId::PtLfo:  return (getLedByte(0) & 0x10u) == 0;
        case LedId::SyncFm: return (getLedByte(0) & 0x01u) == 0;
        case LedId::Vco1:   return (getLedByte(1) & 0x01u) == 0;
        case LedId::Vco2:   return (getLedByte(1) & 0x10u) == 0;
        case LedId::MixVcf: return (getLedByte(2) & 0x10u) == 0;
        case LedId::Vcf:    return (getLedByte(2) & 0x01u) == 0;
        case LedId::Vca:    return (getLedByte(3) & 0x01u) == 0;
        case LedId::Assign: return (getLedByte(3) & 0x10u) == 0;
    }
    return false;
}

void AN1xBoard::loadSram(const uint8_t* data, size_t len) {
    if (!data) return;
    size_t n = std::min(len, kSramSize);
    std::memcpy(sram_.data(), data, n);
    ++sramVoiceWriteGen_;
}

int AN1xBoard::getCurrentVoiceNumber() const {
    return int(sram_[0x2B6E5u] & 0x7Fu);
}

std::string AN1xBoard::getVoiceName(int voice0to127) const {
    int idx = std::clamp(voice0to127, 0, 127);
    size_t off = size_t(idx) * 0x0496u;
    std::string name(10, ' ');
    for (int i = 0; i < 10; ++i) {
        uint8_t ch = sram_[off + size_t(i)];
        name[size_t(i)] = (ch >= 0x20 && ch < 0x7F) ? char(ch) : ' ';
    }
    return name;
}

std::string AN1xBoard::getFactoryVoiceName(int voice0to127) const {
    if (!romLoaded_ || rom_.size() < kFactoryVoicesRomOffset + 128u * kVoiceSramSize) return {};
    const int idx = std::clamp(voice0to127, 0, 127);
    const size_t off = kFactoryVoicesRomOffset + size_t(idx) * kVoiceSramSize;
    std::string name(10, ' ');
    for (int i = 0; i < 10; ++i) {
        const uint8_t ch = rom_[off + size_t(i)];
        name[size_t(i)] = (ch >= 0x20 && ch < 0x7F) ? char(ch) : ' ';
    }
    return name;
}

bool AN1xBoard::readFactoryVoice(int voice0to127, uint8_t* out1174) const {
    if (!out1174 || voice0to127 < 0 || voice0to127 >= 128
        || !romLoaded_ || rom_.size() < kFactoryVoicesRomOffset + 128u * kVoiceSramSize) {
        return false;
    }
    std::memcpy(out1174, rom_.data() + kFactoryVoicesRomOffset + size_t(voice0to127) * kVoiceSramSize, kVoiceSramSize);
    return true;
}

std::string AN1xBoard::getCurrentVoiceName() const {
    std::string name(10, ' ');
    for (int i = 0; i < 10; ++i) {
        uint8_t ch = sram_[0x29100u + size_t(i)];
        name[size_t(i)] = (ch >= 0x20 && ch < 0x7F) ? char(ch) : ' ';
    }
    return name;
}

void AN1xBoard::copyScopeSamples(float* out, int count) const {
    if (!out || count <= 0) return;
    int n = std::min(count, kScopeSize);
    int start = (scopeWriteIdx_ - n) & (kScopeSize - 1);
    for (int i = 0; i < n; ++i) {
        out[i] = scopeRing_[size_t((start + i) & (kScopeSize - 1))];
    }
}

void AN1xBoard::decayMeters() {
    peakL_ *= 0.85f;
    peakR_ *= 0.85f;
    if (peakL_ < 1e-5f) peakL_ = 0.0f;
    if (peakR_ < 1e-5f) peakR_ = 0.0f;
    for (float& v : voiceLevels_) {
        v *= 0.82f;
        if (v < 1e-4f) v = 0.0f;
    }
}

void AN1xBoard::syncEffectsFromSram() {
    // Sync authentic AN1x Voice Common FX parameters from live Edit Buffer @ 0x229100
    auto readU14 = [](const uint8_t* ptr) noexcept -> uint16_t {
        return uint16_t((uint16_t(ptr[0] & 0x7Fu) << 7) | uint16_t(ptr[1] & 0x7Fu));
    };

    const uint8_t* c = sram_.data() + 0x29100u;
    MdspEffects::Params p{};
    p.enabled = fxEnabled_;

    // Variation Effect (+0x1A = Type 0..13 -> MdspEffects 1..14, +0x1C..+0x27 = 14-bit P1..P6).
    // +0x23 is only the low 7 bits of P4 (not a universal Dry/Wet byte), so never gate on it.
    const uint8_t vType = c[0x1A];
    uint16_t vp[6]{};
    for (int i = 0; i < 6; ++i) vp[i] = readU14(c + 0x1C + 2 * i);
    p.variType = (vType < 14) ? uint8_t(vType + 1) : 0;
    p.variP1   = vp[0];
    p.variP2   = vp[1];
    p.variP3   = vp[2];
    p.variP4   = vp[3];
    p.variP5   = vp[4];
    if (vType == 8) {
        // Aural Exciter: P3 is Mix Level (0..100)
        p.variWet = uint8_t((std::min<uint16_t>(vp[2], 100u) * 127u) / 100u);
    } else if (vType <= 4 || vType == 7) {
        // Chorus1/2, Flanger, Symphonic, Phaser, Pitch Change
        p.variWet = 64u;
    } else {
        // AutoPan, Rotary, Compressor, Wah, Distortion, Overdrive, AmpSim (insert)
        p.variWet = 127u;
    }
    if (vType == 11 || vType == 12) {
        p.variOut = uint8_t(std::min<uint16_t>(vp[5], 100u));
    } else if (vType == 13) {
        p.variOut = uint8_t(std::min<uint16_t>(vp[3], 100u));
    }

    // Stereo 3-Band EQ (+0x28 LowFrq, +0x29 LowGain, +0x2A MidFrq, +0x2B MidGain, +0x2C MidReso, +0x2D HiFrq, +0x2E HiGain)
    p.eqLowFreq = c[0x28];
    p.eqLowGain = int8_t(std::clamp(int(c[0x29]) - 64, -12, 12));
    p.eqMidFreq = c[0x2A];
    p.eqMidGain = int8_t(std::clamp(int(c[0x2B]) - 64, -12, 12));
    p.eqMidQ    = c[0x2C];
    p.eqHiFreq  = c[0x2D];
    p.eqHiGain  = int8_t(std::clamp(int(c[0x2E]) - 64, -12, 12));

    // Delay/Reverb Connect (+0x2F: 0=seri, 1=para, 2=r-off, 3=d-off; verified against ROM 0x0F24EA / 0x03A594)
    p.fxConnect = c[0x2F];

    // Stereo Delay (+0x30 Type, +0x31 Return Level, +0x32..+0x3F = seven 14-bit 7+7 DP[0..6])
    p.delayType = c[0x30];
    p.delayLvl  = c[0x31];
    uint16_t dp[7]{};
    for (int i = 0; i < 7; ++i) dp[i] = readU14(c + 0x32 + 2 * i);
    p.delayTime = dp[0];
    switch (p.delayType) {
        case 0: // LCR: DP0=L, DP1=R, DP2=C, DP3=C Level, DP4=FB (0..198, 99=0%)
            p.delayTimeR     = dp[1];
            p.delayTimeC     = dp[2];
            p.delayCenterLvl = uint8_t(std::min<uint16_t>(dp[3], 100u));
            p.delayFb        = uint8_t(std::min<uint16_t>(dp[4], 198u));
            p.delayFbR       = p.delayFb;
            break;
        case 1: // L/R: DP0=L, DP1=R, DP4=FB (0..198, 99=0%)
            p.delayTimeR     = dp[1];
            p.delayFb        = uint8_t(std::min<uint16_t>(dp[4], 198u));
            p.delayFbR       = p.delayFb;
            break;
        case 2: // Echo: DP0=L, DP1=L FB, DP2=R, DP3=R FB
        case 3: // Cross: DP0=L->R, DP1=L->R FB, DP2=R->L, DP3=R->L FB
            p.delayTimeR     = dp[2];
            p.delayFb        = uint8_t(std::min<uint16_t>(dp[1], 198u));
            p.delayFbR       = uint8_t(std::min<uint16_t>(dp[3], 198u));
            break;
        case 4: // Tempo: DP0=Ref Dly (0..10), DP1=Lch Diff, DP2=Rch Diff, DP3=FB
            p.delayTimeC     = dp[1];
            p.delayTimeR     = dp[2];
            p.delayFb        = uint8_t(std::min<uint16_t>(dp[3], 198u));
            p.delayFbR       = p.delayFb;
            break;
        default:
            p.delayTimeR     = dp[1];
            p.delayFb        = uint8_t(std::min<uint16_t>(dp[4], 198u));
            p.delayFbR       = p.delayFb;
            break;
    }

    // Stereo Reverb (+0x40 Type 0..7, +0x41 Return Level, +0x42..+0x43 = 14-bit RP[0] Rev Time 0..69)
    p.revType = c[0x40];
    p.revLvl  = c[0x41];
    p.revTime = uint8_t(std::min<uint16_t>(readU14(c + 0x42), 69u));

    mdsp_.setParams(p);
}

void AN1xBoard::stepSample48k(float& outL, float& outR) {
    if (!romLoaded_) {
        outL = outR = 0.0f;
        return;
    }

    // Run H8/3002 CPU at 16.000 MHz locked to 48,000 Hz sample clock
    cpuCycleAccum_ += kCpuPerSamp;
    const int cycToRun = (cpuCycleAccum_ >= 1.0) ? int(cpuCycleAccum_) : 0;
    if (cycToRun > 0)
        cpuCycleAccum_ -= double(cpu_.runCycles(cycToRun));

    // Run both YSS236-F ("VOP3") synthesis DSP chips (Voices 0..4 and Voices 5..9)
    if (vop3_[0].isRunning() && vop3_[1].isRunning()) {
        Vop3Dsp::runDualSample(vop3_[0], vop3_[1]);
    } else {
        if (vop3_[0].isRunning()) vop3_[0].runSample();
        if (vop3_[1].isRunning()) vop3_[1].runSample();
    }

    // Mix VOP3 #1 & VOP3 #2 serial TDM voice output slots into stereo bus:
    //   out[0]  = Voice 0 (m[03] from st=1FB)
    //   out[8]  = Voice 1 (m[2E] from st=1FC)
    //   out[2]  = Voice 2 (m[1B] from st=1FD)
    //   out[10] = Voice 3 + Voice 4 (m[2F] from st=1FE+1FF)
    //   (out[4] & out[12] carry aux/LFO2 m[07] and are NOT audio buses)
    auto tapVop = [](const Vop3Dsp& chip) -> float {
        double sum = Yss236Core::dac(chip.core.out[0])
                   + Yss236Core::dac(chip.core.out[8])
                   + Yss236Core::dac(chip.core.out[2])
                   + Yss236Core::dac(chip.core.out[10]);
        return float(sum * (1.0 / Vop3Dsp::WORD));
    };

    float v0 = vop3_[0].isRunning() ? tapVop(vop3_[0]) : 0.0f;
    float v1 = vop3_[1].isRunning() ? tapVop(vop3_[1]) : 0.0f;

    // Combine both VOP3 chips (each carries 5 voices of the 10-voice AN1x engine)
    float sumL = (v0 + v1) * 0.85f;
    float sumR = (v0 + v1) * 0.85f;

    if (++fxSyncCounter_ >= 128) {
        fxSyncCounter_ = 0;
        syncEffectsFromSram();
    }

    float fxL = sumL, fxR = sumR;
    mdsp_.processSample(sumL, sumR, fxL, fxR);

    // Analog output AC-coupling DC blocker (~5 Hz HPF at 44.1 kHz; exp(-2*pi*5/44100))
    constexpr float kDcR = 0.9992879f;
    float dcL = fxL - dcX1L_ + kDcR * dcY1L_;
    float dcR = fxR - dcX1R_ + kDcR * dcY1R_;
    if (dcL > -1e-20f && dcL < 1e-20f) dcL = 0.0f;
    if (dcR > -1e-20f && dcR < 1e-20f) dcR = 0.0f;
    dcX1L_ = fxL; dcY1L_ = dcL;
    dcX1R_ = fxR; dcY1R_ = dcR;

    // Smooth masterGain over 5 ms (221 samples at 44.1 kHz); leave limiting to SafetyLimiter after resampling.
    constexpr int kMasterRampLen = 221;
    if (masterGainCur_ < 0.0f) {
        masterGainCur_ = masterGainTarget_ = masterGain_;
        masterGainLeft_ = 0;
    } else if (std::fabs(masterGain_ - masterGainTarget_) > 0.0f) {
        masterGainTarget_ = masterGain_;
        masterGainStep_ = (masterGainTarget_ - masterGainCur_) / static_cast<float>(kMasterRampLen);
        masterGainLeft_ = kMasterRampLen;
    }
    if (masterGainLeft_ > 0)
        masterGainCur_ = (--masterGainLeft_ > 0) ? (masterGainCur_ + masterGainStep_) : masterGainTarget_;

    const float rawL = dcL * masterGainCur_;
    const float rawR = dcR * masterGainCur_;
    outL = std::isfinite(rawL) ? rawL : 0.0f;
    outR = std::isfinite(rawR) ? rawR : 0.0f;

    scopeRing_[size_t(scopeWriteIdx_)] = 0.5f * (outL + outR);
    scopeWriteIdx_ = (scopeWriteIdx_ + 1) & (kScopeSize - 1);

    float aL = std::fabs(outL);
    float aR = std::fabs(outR);
    if (aL > peakL_) peakL_ = aL;
    if (aR > peakR_) peakR_ = aR;

    // Track per-voice post-VCA amplitude (r[5C..60] on VOP3 #1 & #2) for 10-voice panel LEDs
    for (int chip = 0; chip < 2; ++chip) {
        if (!vop3_[chip].isRunning()) continue;
        const double* regs = vop3_[chip].core.bank_ + Yss236Core::kROff;
        for (int v = 0; v < 5; ++v) {
            float lvl = std::clamp(float(std::fabs(regs[0x5C + v])) * 0.16f, 0.0f, 1.0f);
            int idx = chip * 5 + v;
            if (lvl > voiceLevels_[size_t(idx)]) voiceLevels_[size_t(idx)] = lvl;
        }
    }
}

void AN1xBoard::renderAudio(float* outL, float* outR, int numSamples) {
    if (numSamples <= 0 || !outL || !outR) return;
    if (!romLoaded_) {
        std::memset(outL, 0, size_t(numSamples) * sizeof(float));
        std::memset(outR, 0, size_t(numSamples) * sizeof(float));
        return;
    }

    if (std::fabs(hostSr_ - kInternalSr) < 1.0) {
        for (int i = 0; i < numSamples; ++i) {
            stepSample48k(outL[i], outR[i]);
        }
        return;
    }

    auto hermite4 = [](const float h[4], float f) -> float {
        float c0 = h[1];
        float c1 = 0.5f * (h[2] - h[0]);
        float c2 = h[0] - 2.5f * h[1] + 2.0f * h[2] - 0.5f * h[3];
        float c3 = 0.5f * (h[3] - h[0]) + 1.5f * (h[1] - h[2]);
        return ((c3 * f + c2) * f + c1) * f + c0;
    };

    const double stepRatio = kInternalSr / hostSr_;
    for (int i = 0; i < numSamples; ++i) {
        resamplePhase_ += stepRatio;
        while (resamplePhase_ >= 1.0) {
            float nl = 0.0f, nr = 0.0f;
            stepSample48k(nl, nr);
            if (reconActive_) {
                nl = reconL_[1].process(reconL_[0].process(nl));
                nr = reconR_[1].process(reconR_[0].process(nr));
            }
            histL_[0] = histL_[1]; histL_[1] = histL_[2]; histL_[2] = histL_[3]; histL_[3] = nl;
            histR_[0] = histR_[1]; histR_[1] = histR_[2]; histR_[2] = histR_[3]; histR_[3] = nr;
            resamplePhase_ -= 1.0;
        }
        float frac = float(resamplePhase_);
        outL[i] = hermite4(histL_, frac);
        outR[i] = hermite4(histR_, frac);
    }
}

// -----------------------------------------------------------------------------
// H8Bus Hardware Address Decoding
// -----------------------------------------------------------------------------

uint8_t AN1xBoard::read8(uint32_t addr) {
    addr &= 0x00FFFFFFu;
    if (addr < kRomSize) {
        return rom_[addr];
    }
    if (addr >= 0x200000u && addr < 0x240000u) {
        return sram_[addr - 0x200000u];
    }
    if (addr >= 0x400000u && addr < 0x400040u) {
        return mdsp_.read8(addr - 0x400000u);
    }
    if (addr >= 0x440000u && addr < 0x440100u) {
        uint16_t w = vop3_[0].readReg((addr - 0x440000u) >> 1);
        return (addr & 1u) ? uint8_t(w & 0xFFu) : uint8_t(w >> 8);
    }
    if (addr >= 0x480000u && addr < 0x480100u) {
        uint16_t w = vop3_[1].readReg((addr - 0x480000u) >> 1);
        return (addr & 1u) ? uint8_t(w & 0xFFu) : uint8_t(w >> 8);
    }
    if (addr == 0x600000u) {
        // PKS 61-key scanner shift register (0xFF = no key event)
        return 0xFFu;
    }
    if (addr == 0x680000u) {
        // Front-panel switch matrix active-low readback
        return uint8_t(~switchMatrix_[switchCol_ & 7u]);
    }
    return 0xFFu;
}

void AN1xBoard::write8(uint32_t addr, uint8_t val) {
    addr &= 0x00FFFFFFu;
    if (addr >= 0x200000u && addr < 0x240000u) {
        const uint32_t off = addr - 0x200000u;
        sram_[off] = val;
        if (off < kVoicesRegionBytes) ++sramVoiceWriteGen_;
        return;
    }
    if (addr >= 0x400000u && addr < 0x400040u) {
        mdsp_.write8(addr - 0x400000u, val);
        return;
    }
}

uint16_t AN1xBoard::read16(uint32_t addr) {
    addr &= 0x00FFFFFEu;
    if (addr < kRomSize) {
        return uint16_t((uint16_t(rom_[addr]) << 8) | rom_[addr + 1]);
    }
    if (addr >= 0x200000u && addr < 0x240000u) {
        uint32_t off = addr - 0x200000u;
        return uint16_t((uint16_t(sram_[off]) << 8) | sram_[off + 1]);
    }
    if (addr >= 0x440000u && addr < 0x440100u) {
        return vop3_[0].readReg((addr - 0x440000u) >> 1);
    }
    if (addr >= 0x480000u && addr < 0x480100u) {
        return vop3_[1].readReg((addr - 0x480000u) >> 1);
    }
    return H8Bus::read16(addr);
}

void AN1xBoard::write16(uint32_t addr, uint16_t val) {
    addr &= 0x00FFFFFEu;
    if (addr >= 0x200000u && addr < 0x240000u) {
        uint32_t off = addr - 0x200000u;
        sram_[off]     = uint8_t(val >> 8);
        sram_[off + 1] = uint8_t(val & 0xFFu);
        if (off < kVoicesRegionBytes) ++sramVoiceWriteGen_;
        return;
    }
    if (addr >= 0x440000u && addr < 0x440100u) {
        vop3_[0].writeReg((addr - 0x440000u) >> 1, val);
        return;
    }
    if (addr >= 0x480000u && addr < 0x480100u) {
        vop3_[1].writeReg((addr - 0x480000u) >> 1, val);
        return;
    }
    H8Bus::write16(addr, val);
}

uint8_t AN1xBoard::onPortRead(uint8_t sfrOffset, uint8_t latchedOut, uint8_t ddr) {
    (void)ddr;
    if (sfrOffset == 0xD2) {
        // Port 9 DR: Bit 2 = 0 signals Dual-VOP3 (10-voice AN1x DM board) to 0x06C552!
        return uint8_t(latchedOut & ~0x04u);
    }
    if (sfrOffset == 0xD6) {
        return lcd_.filterPortBRead(latchedOut);
    }
    return latchedOut;
}

void AN1xBoard::onPortWrite(uint8_t sfrOffset, uint8_t val, uint8_t prevVal) {
    (void)prevVal;
    if (sfrOffset == 0xCB) {
        // Port 6 DR: switch/LED matrix column select (bits 2..0)
        switchCol_ = val & 0x07u;
    } else if (sfrOffset == 0xD6) {
        // Port B DR: bit 3 = external 4053 ADC multiplexer bank select
        adcMuxSel_ = (val >> 3) & 0x01u;
        lcd_.onPortWrite(sfrOffset, val);
    } else if (sfrOffset == 0xD2 || sfrOffset == 0xD3) {
        lcd_.onPortWrite(sfrOffset, val);
    }
}

uint16_t AN1xBoard::onAdcSample(int channel) {
    int idx = (adcMuxSel_ ? 8 : 0) + (channel & 7);
    return adcValues_[size_t(idx & 15)];
}

void AN1xBoard::onSci1TxByte(uint8_t byte) {
    const size_t next = (midiOutHead_ + 1) & (kMidiOutCap - 1);
    if (next == midiOutTail_) return;
    midiOutRing_[midiOutHead_] = byte;
    midiOutHead_ = next;
}

bool AN1xBoard::isIrq4Asserted() const {
    return vop3_[0].isIrqPending() || vop3_[1].isIrqPending();
}

void AN1xBoard::cloneFrom(const AN1xBoard& src) {
    if (this == &src) return;
    rom_ = src.rom_;
    sram_ = src.sram_;
    romLoaded_ = src.romLoaded_;
    cpu_.setFastMemory(rom_.data(), uint32_t(kRomSize), sram_.data(), 0x200000u, uint32_t(kSramSize), uint32_t(kVoicesRegionBytes));
    auto cpuState = src.cpu_.captureState();
    cpuState.sci1RxHead = 0;
    cpuState.sci1RxTail = 0;
    cpuState.sci1RxCount = 0;
    cpu_.restoreState(cpuState);
    vop3_[0] = src.vop3_[0];
    vop3_[1] = src.vop3_[1];
    mdsp_ = src.mdsp_;
    mdsp_.clearAudioState();
    lcd_ = src.lcd_;
    switchMatrix_.fill(0);
    switchCol_ = 0;
    adcMuxSel_ = src.adcMuxSel_;
    adcValues_ = src.adcValues_;
    midiOutHead_ = 0;
    midiOutTail_ = 0;
    cpuCycleAccum_ = src.cpuCycleAccum_;
    setHostSampleRate(src.hostSr_);
    std::memset(histL_, 0, sizeof(histL_));
    std::memset(histR_, 0, sizeof(histR_));
    masterGain_ = src.masterGain_;
    masterGainCur_ = src.masterGain_;
    masterGainTarget_ = src.masterGain_;
    masterGainStep_ = 0.0f;
    masterGainLeft_ = 0;
    fxEnabled_ = src.fxEnabled_;
    peakL_ = 0.0f;
    peakR_ = 0.0f;
    dcX1L_ = 0.0f;
    dcY1L_ = 0.0f;
    dcX1R_ = 0.0f;
    dcY1R_ = 0.0f;
    voiceLevels_.fill(0.0f);
    scopeRing_.fill(0.0f);
    scopeWriteIdx_ = 0;
    fxSyncCounter_ = src.fxSyncCounter_;
}

bool AN1xBoard::noteRequiresPrimaryBoard(int note) const noexcept {
    // Arp/Step Sequencer (+0x50) must see all chord notes on one board.
    if (sram_[kEditBufOffset + 0x50u] != 0u) return true;

    const uint8_t sceneSel = sram_[kEditBufOffset + 0x0Bu];
    const uint8_t layerMode = sram_[kEditBufOffset + 0x0Cu];
    const bool s1Mono = sram_[kScene1Offset] != 0u;
    const bool s2Mono = sram_[kScene2Offset] != 0u;

    if (layerMode <= 1u) return (sceneSel == 2u) ? s2Mono : s1Mono;
    if (layerMode <= 3u) return s1Mono || s2Mono;

    const int splitPt = int(sram_[kEditBufOffset + 0x12u]);
    if (note < splitPt) return s1Mono;
    if (note > splitPt) return s2Mono;
    return s1Mono || s2Mono;
}

bool AN1xBoard::hasFxTailEnabled() const noexcept {
    if (!fxEnabled_) return false;
    const auto& fx = mdsp_.getParams();
    return fx.delayLvl > 0u || fx.revLvl > 0u;
}

} // namespace openan1x
