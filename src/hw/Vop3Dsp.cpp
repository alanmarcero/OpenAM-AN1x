/*
 * Derived from musicastudio/VOP3 (BSD-3-Clause)
 * Copyright (c) Wouter van Nifterick, Zhiyuan Wan, and James Hansen.
 * Adapted for OpenAN1x (AN1x Dual-VOP3 Hardware Emulator).
 */
#include "Vop3Dsp.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace openan1x {

using namespace vop3reg;

namespace {
const std::array<double, 256> kEgRateLut = [] {
    std::array<double, 256> lut{};
    int rateIdx = 0;
    std::generate(lut.begin(), lut.end(), [&rateIdx] {
        const double rate = static_cast<double>(rateIdx++);
        return 1.0 - std::exp(-std::log(3.0) / (Vop3Dsp::FEG_SEG_S * Vop3Dsp::SR * std::exp2(rate / Vop3Dsp::FEG_RATE_OCT)));
    });
    return lut;
}();
} // namespace

Vop3Dsp::Vop3Dsp() {
    reset(false);
}

void Vop3Dsp::reset(bool keepMaskRom) {
    core.reset(keepMaskRom);
    select_ = 0;
    std::memset(lfoReg_, 0, sizeof(lfoReg_));
    std::memset(lfoDc_, 0, sizeof(lfoDc_));
    std::fill(std::begin(lfoSlewK_), std::end(lfoSlewK_), 1.0);
    std::memset(phase_, 0, sizeof(phase_));
    std::memset(hold_, 0, sizeof(hold_));
    rnd_ = 1;
    for (auto& g : eg_) {
        g = Eg{};
        g.rate = 255;
    }
    done_ = 0;
    enable_ = 0;
    std::memset(config_, 0, sizeof(config_));
    uploading_ = 0;
    running_ = false;
    writeCount_ = 0;
}

std::shared_ptr<const Yss236Core::MaskRomTable> Vop3Dsp::buildAn1xMaskRom(const uint8_t* cpuRom, size_t cpuRomSize) {
    // AN1x v1.04 CPU ROM contains a big-endian copy of the VOP3 table ROM at 0x0E496C:
    //   +0x0000 (4096 words): exp table           -> Mask ROM 0x0000..0x0FFF
    //   +0x1000 (  16 words): pow2 (single)       -> Mask ROM 0x1000..0x101F (each doubled)
    //   +0x1010 (8192 words): decay (4x res)      -> Mask ROM 0x1020..0x301F
    //   +0x3010 (4096 words): sine (1 cycle)      -> Mask ROM 0x3020..0x401F
    //   +0x4010 (4097 words): clipper (+-18022)   -> Mask ROM 0x4020..0x5020
    constexpr size_t kBase = 0x0E496Cu;
    constexpr size_t kCpuTableWords = 0x5011u;
    if (!cpuRom || cpuRomSize < kBase + kCpuTableWords * 2u) {
        return nullptr;
    }

    auto readWord = [&](size_t wordIdx) -> int16_t {
        size_t off = kBase + wordIdx * 2u;
        uint16_t u = uint16_t((uint16_t(cpuRom[off]) << 8) | cpuRom[off + 1u]);
        return int16_t(u);
    };

    // AN1x Mask ROM (reg 0x05 = 0x0002) stores 16-bit signed words in full VOP3 register units
    // (RANGE = 128.0 => word / 256.0 = int16_t * 2^-8, exact in IEEE-754 float).
    constexpr double kRamScale = Yss236Core::RANGE / 32768.0;

    auto tbl = std::make_shared<Yss236Core::MaskRomTable>();
    tbl->fill(0.0f);

    // 0x0000..0x0FFF: exp (4096 words)
    for (int i = 0; i < 4096; ++i) {
        (*tbl)[size_t(i)] = float(double(readWord(size_t(i))) * kRamScale);
    }
    // 0x1000..0x101F: pow2 (16 words, each stored twice)
    for (int i = 0; i < 16; ++i) {
        float v = float(double(readWord(size_t(0x1000 + i))) * kRamScale);
        (*tbl)[size_t(0x1000 + i * 2)]     = v;
        (*tbl)[size_t(0x1000 + i * 2 + 1)] = v;
    }
    // 0x1020..0x301F: decay (8192 words)
    for (int i = 0; i < 8192; ++i) {
        (*tbl)[size_t(0x1020 + i)] = float(double(readWord(size_t(0x1010 + i))) * kRamScale);
    }
    // 0x3020..0x401F: sine (4096 words)
    for (int i = 0; i < 4096; ++i) {
        (*tbl)[size_t(0x3020 + i)] = float(double(readWord(size_t(0x3010 + i))) * kRamScale);
    }
    // 0x4020..0x5020: primary soft clipper (4097 words, peak +-18022)
    double baseClip[4097];
    for (int i = 0; i < 4097; ++i) {
        double raw = double(readWord(size_t(0x4010 + i)));
        baseClip[i] = raw;
        (*tbl)[size_t(0x4020 + i)] = float(raw * kRamScale);
    }
    // 0x5021..0xF02B: 10 additional scaled soft clippers (4097 words each)
    static constexpr double kClipPeaks[10] = {
        18432.0, 18842.0, 19251.0, 19661.0, 20480.0,
        21299.0, 22938.0, 17613.0, 17203.0, 16794.0
    };
    for (int c = 0; c < 10; ++c) {
        double scale = kClipPeaks[c] / 18022.0;
        int dstBase = 0x5021 + c * 4097;
        for (int i = 0; i < 4097; ++i) {
            double w = std::round(baseClip[i] * scale);
            w = std::clamp(w, -32768.0, 32767.0);
            (*tbl)[size_t(dstBase + i)] = float(w * kRamScale);
        }
    }
    return tbl;
}

void Vop3Dsp::setMaskRom(std::shared_ptr<const Yss236Core::MaskRomTable> rom) {
    core.setMaskRom(std::move(rom));
}

bool Vop3Dsp::loadAn1xMaskRomFromCpuRom(const uint8_t* cpuRom, size_t cpuRomSize) {
    auto rom = buildAn1xMaskRom(cpuRom, cpuRomSize);
    if (!rom) return false;
    setMaskRom(std::move(rom));
    return true;
}

void Vop3Dsp::writeReg(uint32_t reg, uint16_t v) {
    ++writeCount_;
    reg &= 0xFFu;
    if (reg == SELECT) {
        select_ = v;
        return;
    }

    const int step = select_ & (Yss236Core::STEPS - 1);
    if (select_ & AUTO_INCREMENT) {
        select_ = uint16_t((select_ & ~(Yss236Core::STEPS - 1)) | ((step + 1) & (Yss236Core::STEPS - 1)));
    }

    switch (reg) {
        case PROGRAM - 4: case PROGRAM - 3: case PROGRAM - 2: case PROGRAM - 1:
        case PROGRAM:
            core.prog[step][PROGRAM - reg] = v;
            core.decode(step);
            break;
        case COEF:
            core.setCoef(step, v);
            break;
        case TAG:
            core.tag[step] = uint8_t(v);
            break;
        case SLOT_HIGH:
        case SLOT_LOW:
            core.setSlot(step & (Yss236Core::SLOTS - 1), int(reg - SLOT_HIGH), v);
            break;
        case TRIGGER:
            core.trigger();
            break;
        case CONFIG:
            if (step < 16) config_[step] = v;
            break;
        case UPLOAD_CTRL:
            // AN1x 0x0565DC writes 0x0001 to stop DSP; 0x0565FC writes 0x0000 to start DSP
            running_ = ((v & 1u) == 0);
            break;
        case UPLOADING:
            uploading_ = v;
            break;
        case LFO_RESET:
            for (int n = 0; n < Yss236Core::LFOS; ++n) {
                if ((v >> n) & 1u) {
                    phase_[n] = uint32_t(lfoReg_[n][1] & 0x1Fu) << 27;
                }
            }
            break;
        case EG_STATUS:
            enable_ = v;
            break;
        case LFO_SPEED: case LFO_WAVE: case LFO_DEPTH: case LFO_DIRECTION:
        case LFO_REG28: case LFO_SLEW: case LFO_MODE: {
            int idx = step & (Yss236Core::LFOS - 1);
            lfoReg_[idx][reg - LFO_SPEED] = v;
            if (reg == LFO_SLEW)
                lfoSlewK_[idx] = 1.0 / (1.0 + double(v) * 0.5);
            // If instant jump (slew == 0) on a DC/pitch channel, latch immediately
            if (reg == LFO_DIRECTION && lfoReg_[idx][LFO_MODE - LFO_SPEED] == 0 && lfoReg_[idx][LFO_SLEW - LFO_SPEED] == 0) {
                lfoDc_[idx] = double(int16_t(v)) * (Yss236Core::RANGE / 32768.0);
            }
            break;
        }
        case EG_RATE: case EG_TARGET: case EG_AIM:
            if (step < 16) egWrite(step, reg, v);
            break;
        default:
            break;
    }
}

uint16_t Vop3Dsp::readReg(uint32_t reg) const {
    reg &= 0xFFu;
    if (reg == EG_STATUS) {
        const uint16_t p = done_ & enable_;
        if (!p) return 0;
        int n = 0;
        while (!((p >> n) & 1u)) ++n;
        return uint16_t(0x10u | n);
    }
    if (reg == EG_LEVEL) {
        // AN1x EG driver reads current EG level at +0x44 (reg 0x22), expecting level << 6
        int n = select_ & 15;
        int16_t lv = int16_t(std::clamp(std::lround(eg_[n].level), -512L, 511L));
        return uint16_t(uint16_t(lv) << 6);
    }
    if (reg == UPLOAD_CTRL) {
        // AN1x boot wait (0x056788) polls status bit 0x8000 at +0x02 (reg 0x01)
        return running_ ? 0x0000u : 0x8000u;
    }
    return 0;
}

void Vop3Dsp::egWrite(int n, uint32_t reg, uint16_t v) {
    Eg& g = eg_[n];
    if (reg == EG_AIM) {
        g.aim = int16_t(v);
    }
    if (reg == EG_TARGET) {
        g.target = int16_t(v);
    }
    const bool hasTarget = (g.target >= -512 && g.target <= 511);
    const double targetLevel = g.target;
    if (reg == EG_RATE) {
        g.rate = uint8_t(v);
        g.k = kEgRateLut[g.rate];
        done_ &= uint16_t(~(1u << n)); // acknowledge segment completion
        if (!g.rate) {
            const double aimClamped = std::clamp(double(g.aim), -512.0, 511.0);
            g.level = hasTarget ? targetLevel : aimClamped;
            g.side = 0;
            g.flat = 0;
        }
        return;
    }
    if (reg == EG_TARGET) {
        if (!g.rate && hasTarget) {
            g.level = targetLevel;
        }
        const double d = g.level - targetLevel;
        g.side = 0;
        if (hasTarget && d > 0.0) g.side = 1;
        if (hasTarget && d < 0.0) g.side = -1;
    }

    // Arm the 0.78 s flat-hold timer only when target comparator is enabled in [-512, 511] and aim == target.
    constexpr int32_t kFlatSamples = static_cast<int32_t>(FEG_FLAT_S * SR);
    const bool isFlatHold = hasTarget && g.side != 0 && g.aim == g.target
                         && std::fabs(g.level - targetLevel) <= 2.0;
    g.flat = isFlatHold ? kFlatSamples : 0;
}

float Vop3Dsp::evalLfo(int n) const {
    const uint16_t* reg = lfoReg_[n];
    const float x = float(phase_[n]) * (1.0f / 4294967296.0f);
    float v = 0.0f;
    const bool bipolar = (reg[1] & 0x1000u) != 0;
    switch ((reg[1] >> 5) & 7u) {
        case SAW_DOWN:    v = bipolar ? (1.0f - 2.0f * x) : (1.0f - x); break;
        case SAW_UP:      v = bipolar ? (2.0f * x - 1.0f) : x; break;
        case SQUARE:      v = (x < 0.5f) ? 1.0f : -1.0f; break;
        case SINE:        v = std::sin(2.0f * 3.14159265358979323846f * x); break;
        case SAMPLE_HOLD: v = hold_[n]; break;
        default:
            v = bipolar ? (x < 0.25f ? 4.0f * x : (x < 0.75f ? 2.0f - 4.0f * x : 4.0f * x - 4.0f))
                        : (x < 0.5f  ? 2.0f * x : 2.0f - 2.0f * x);
            break;
    }
    if (bipolar) {
        if (reg[3] & 0x4000u) v *= 0.5f;
    } else if (reg[3] & 0x8000u) {
        v -= 0.5f;
    }
    return v * (float(reg[2]) * (1.0f / 32768.0f));
}

void Vop3Dsp::prepareSampleInputs() {
    for (int n = 0; n < 16; ++n) {
        Eg& g = eg_[n];
        if (g.rate && g.rate != 255) {
            g.level = std::clamp(g.level + (double(g.aim) - g.level) * g.k, -512.0, 511.0);
            const bool flatDone = (g.flat > 0) && (--g.flat == 0);
            const bool crossed = (g.flat == 0) && (g.side != 0)
                              && ((g.level - double(g.target)) * double(g.side) <= 0.0);
            if (flatDone || crossed) {
                g.level = double(g.target);
                g.side = 0;
                done_ |= uint16_t(1u << n);
            }
        }
        core.in[3][n] = g.level * (Yss236Core::RANGE / 512.0);
    }

    std::array<double, Yss236Core::LFOS> rawLfo{};
    for (int n = 0; n < Yss236Core::LFOS; ++n) {
        const uint16_t* reg = lfoReg_[n];
        const bool isOscMode = (reg[6] != 0) || (reg[2] != 0); // reg 0x2A != 0 or depth != 0
        if (isOscMode) {
            const uint32_t was = phase_[n];
            phase_[n] = was + (uint32_t(reg[0] & 0x3FFu) << 12);
            if (((reg[1] >> 5) & 7u) == SAMPLE_HOLD && phase_[n] < was) {
                rnd_ = rnd_ * 1664525u + 1013904223u;
                hold_[n] = float(int16_t(rnd_ >> 16)) * (1.0f / 32768.0f);
            }
            rawLfo[size_t(n)] = double(evalLfo(n)) * Yss236Core::RANGE;
        } else {
            // AN1x DC / Portamento Pitch Smoother mode (reg 0x27 = signed 16-bit target, reg 0x29 = slew)
            const double target = double(int16_t(reg[3])) * (Yss236Core::RANGE / 32768.0);
            const uint16_t slew = reg[5];
            if (slew == 0 || slew <= 0x0018u) {
                lfoDc_[n] = target;
            } else {
                // Smooth exponential portamento toward target
                lfoDc_[n] += (target - lfoDc_[n]) * lfoSlewK_[n];
                if (std::abs(lfoDc_[n]) < 1.0e-24)
                    lfoDc_[n] = 0.0;
            }
            rawLfo[size_t(n)] = lfoDc_[n];
        }
    }

    int ch = 0;
    std::generate_n(core.lfo, Yss236Core::LFOS, [&]() {
        const int i = ch++;
        return (lfoReg_[i][1] & 0x0400u) ? (rawLfo[size_t(i)] + rawLfo[size_t((i - 1) & 15)]) : rawLfo[size_t(i)];
    });
}

void Vop3Dsp::runSample() {
    prepareSampleInputs();
    core.pass();
}

void Vop3Dsp::runDualSample(Vop3Dsp& v0, Vop3Dsp& v1) {
    v0.prepareSampleInputs();
    v1.prepareSampleInputs();
    Yss236Core::passDual(v0.core, v1.core);
}

} // namespace openan1x
