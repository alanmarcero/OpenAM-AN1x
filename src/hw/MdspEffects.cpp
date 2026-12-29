/* SPDX-License-Identifier: MPL-2.0 */
#include "MdspEffects.h"
#include <algorithm>
#include <cmath>

namespace openan1x {

namespace {
constexpr float kPi    = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr int kCombLenL[4] = { 1687, 1901, 2111, 2347 };
constexpr int kCombLenR[4] = { 1723, 1949, 2153, 2389 };
constexpr int kAllpLenL[2] = { 347, 113 };
constexpr int kAllpLenR[2] = { 373, 127 };

// Exact AN1x 61-step EQ/HPF/LPF frequency table from v1.04 ROM @ 0x0BD063
constexpr float kEqFreqHz[61] = {
       20.f,    22.f,    25.f,    28.f,    32.f,    36.f,    40.f,    45.f,    50.f,    56.f,
       63.f,    70.f,    80.f,    90.f,   100.f,   110.f,   125.f,   140.f,   160.f,   180.f,
      200.f,   225.f,   250.f,   280.f,   315.f,   355.f,   400.f,   450.f,   500.f,   560.f,
      630.f,   700.f,   800.f,   900.f,  1000.f,  1100.f,  1200.f,  1400.f,  1600.f,  1800.f,
     2000.f,  2200.f,  2500.f,  2800.f,  3200.f,  3600.f,  4000.f,  4500.f,  5000.f,  5600.f,
     6300.f,  7000.f,  8000.f,  9000.f, 10000.f, 11000.f, 12000.f, 14000.f, 16000.f, 18000.f,
    20000.f
};

constexpr float kTempoBeats[11] = {
    0.25f, 1.0f / 3.0f, 0.5f, 0.75f, 2.0f / 3.0f, 1.0f, 1.5f, 4.0f / 3.0f, 2.0f, 3.0f, 4.0f
};

constexpr float kCompRatios[8] = { 1.5f, 2.0f, 3.0f, 4.0f, 6.0f, 8.0f, 10.0f, 20.0f };

struct RevProfile {
    float scale;
    float rtBase;
    float rtRange;
    float damp;
};
// Hall 1..3, Room 1..2, Stage 1..2, Plate
constexpr RevProfile kRevProfiles[8] = {
    { 1.00f, 0.74f, 0.20f, 0.28f },
    { 1.12f, 0.78f, 0.17f, 0.36f },
    { 1.24f, 0.80f, 0.15f, 0.22f },
    { 0.62f, 0.60f, 0.22f, 0.34f },
    { 0.76f, 0.66f, 0.22f, 0.42f },
    { 0.88f, 0.70f, 0.22f, 0.26f },
    { 0.96f, 0.75f, 0.19f, 0.30f },
    { 0.72f, 0.76f, 0.19f, 0.12f },
};

inline float flushDenorm(float x) noexcept {
    return (x > -1e-20f && x < 1e-20f) ? 0.0f : x;
}

inline float freqFromIdx(int idx) noexcept {
    return kEqFreqHz[std::clamp(idx, 0, 60)];
}

inline float fbFromAn1x(uint16_t raw) noexcept {
    const float v = float(std::min<uint16_t>(raw, 198u));
    return std::clamp((v - 99.0f) / 99.0f, -0.88f, 0.88f);
}

inline float clampDelaySamples(float ms, float maxSamples) noexcept {
    return std::clamp(ms * float(MdspEffects::kSampleRate) * 0.001f, 1.0f, maxSamples);
}

void setShelfCoeffs(float& b0, float& b1, float& b2, float& a1, float& a2,
                    float fc, float gainDb, bool highShelf) noexcept {
    const float f = std::clamp(fc, 20.0f, float(MdspEffects::kSampleRate) * 0.45f);
    const float A = std::pow(10.0f, std::clamp(gainDb, -12.0f, 12.0f) / 40.0f);
    const float w0 = kTwoPi * f / float(MdspEffects::kSampleRate);
    const float cw = std::cos(w0);
    const float sw = std::sin(w0);
    const float alpha = sw * 0.70710678f; // S = 1.0 -> sqrt(2)/2
    const float sA = 2.0f * std::sqrt(A) * alpha;
    const float ap1 = A + 1.0f;
    const float am1 = A - 1.0f;
    const float sgn = highShelf ? -1.0f : 1.0f;
    const float a0 = ap1 + sgn * am1 * cw + sA;
    const float ia0 = 1.0f / a0;
    b0 = A * (ap1 - sgn * am1 * cw + sA) * ia0;
    b1 = sgn * 2.0f * A * (am1 - sgn * ap1 * cw) * ia0;
    b2 = A * (ap1 - sgn * am1 * cw - sA) * ia0;
    a1 = -sgn * 2.0f * (am1 + sgn * ap1 * cw) * ia0;
    a2 = (ap1 + sgn * am1 * cw - sA) * ia0;
}

void setPeakingCoeffs(float& b0, float& b1, float& b2, float& a1, float& a2,
                      float fc, float gainDb, float q) noexcept {
    const float f = std::clamp(fc, 20.0f, float(MdspEffects::kSampleRate) * 0.45f);
    const float A = std::pow(10.0f, std::clamp(gainDb, -12.0f, 12.0f) / 40.0f);
    const float w0 = kTwoPi * f / float(MdspEffects::kSampleRate);
    const float cw = std::cos(w0);
    const float sw = std::sin(w0);
    const float alpha = sw / (2.0f * std::clamp(q, 0.5f, 12.0f));
    const float a0 = 1.0f + alpha / A;
    const float ia0 = 1.0f / a0;
    b0 = (1.0f + alpha * A) * ia0;
    b1 = (-2.0f * cw) * ia0;
    b2 = (1.0f - alpha * A) * ia0;
    a1 = (-2.0f * cw) * ia0;
    a2 = (1.0f - alpha / A) * ia0;
}
} // namespace

float MdspEffects::Biquad::process(int ch, float x) {
    float y = b0 * x + z1[ch];
    z1[ch] = flushDenorm(b1 * x - a1 * y + z2[ch]);
    z2[ch] = flushDenorm(b2 * x - a2 * y);
    return y;
}

MdspEffects::MdspEffects() {
    modBufL_.assign(4096, 0.0f);
    modBufR_.assign(4096, 0.0f);
    dlyBufL_.assign(65536, 0.0f);
    dlyBufR_.assign(65536, 0.0f);
    constexpr float kMaxRevScale = 1.30f;
    for (int i = 0; i < kNumCombs; ++i) {
        combL_[i].assign(size_t(std::ceil(kCombLenL[i] * kMaxRevScale)) + 1u, 0.0f);
        combR_[i].assign(size_t(std::ceil(kCombLenR[i] * kMaxRevScale)) + 1u, 0.0f);
    }
    for (int i = 0; i < kNumAllp; ++i) {
        allpL_[i].assign(size_t(std::ceil(kAllpLenL[i] * kMaxRevScale)) + 1u, 0.0f);
        allpR_[i].assign(size_t(std::ceil(kAllpLenR[i] * kMaxRevScale)) + 1u, 0.0f);
    }
    reset();
}

void MdspEffects::clearAudioState() {
    std::fill(modBufL_.begin(), modBufL_.end(), 0.0f);
    std::fill(modBufR_.begin(), modBufR_.end(), 0.0f);
    modWriteIdx_ = 0;
    rotLpL_ = rotLpR_ = 0.0f;
    modFbL_ = modFbR_ = 0.0f;
    for (int i = 0; i < 4; ++i) { phaserAp_[i][0] = phaserAp_[i][1] = 0.0f; }
    phaserFbL_ = phaserFbR_ = 0.0f;
    excHpL_ = excHpR_ = 0.0f;
    compEnv_ = 0.0f;
    wahEnv_ = 0.0f;
    wahLp_[0] = wahLp_[1] = wahBp_[0] = wahBp_[1] = 0.0f;
    for (int c = 0; c < 2; ++c) { drvLp_[c][0] = drvLp_[c][1] = 0.0f; }

    if (dlyDirtyCount_ > 0) {
        std::fill(dlyBufL_.begin(), dlyBufL_.end(), 0.0f);
        std::fill(dlyBufR_.begin(), dlyBufR_.end(), 0.0f);
        dlyDirtyCount_ = 0;
    }
    dlyWriteIdx_ = 0;
    dlyLpL_ = dlyLpR_ = 0.0f;

    for (int i = 0; i < kNumCombs; ++i) {
        std::fill(combL_[i].begin(), combL_[i].end(), 0.0f);
        std::fill(combR_[i].begin(), combR_[i].end(), 0.0f);
        combIdxL_[i] = combIdxR_[i] = 0;
        combLpL_[i] = combLpR_[i] = 0.0f;
    }
    for (int i = 0; i < kNumAllp; ++i) {
        std::fill(allpL_[i].begin(), allpL_[i].end(), 0.0f);
        std::fill(allpR_[i].begin(), allpR_[i].end(), 0.0f);
        allpIdxL_[i] = allpIdxR_[i] = 0;
    }
    eqLow_.resetState();
    eqMid_.resetState();
    eqHi_.resetState();
}

void MdspEffects::reset() {
    addrLatch_ = 0;
    regs_.fill(0);
    mixTable_.fill(0);
    coefTable_.fill(0);
    writeCount_ = 0;
    params_ = Params{};
    lfoPhase_ = 0.0f;
    rotHornPhase_ = rotDrumPhase_ = 0.0f;
    pitchPhase_ = 0.0f;
    clearAudioState();
    updateReverbLengths();
    updateEqCoeffs();
}

void MdspEffects::write8(uint32_t offset, uint8_t val) {
    ++writeCount_;
    uint32_t off = offset & 0x3Fu;
    regs_[off] = val;
    if (off == 0x01) {
        addrLatch_ = val;
    } else if (off == 0x11 && addrLatch_ < mixTable_.size()) {
        mixTable_[addrLatch_] = val;
    } else if (off == 0x13 && addrLatch_ < coefTable_.size()) {
        coefTable_[addrLatch_] = val;
    }
}

uint8_t MdspEffects::read8(uint32_t offset) const {
    uint32_t off = offset & 0x3Fu;
    if (off == 0x05) {
        // AN1x boot/FX-sync poll (0x00D790): waits until (@0x400005 & 0x1F) == 0
        return 0x00;
    }
    return regs_[off];
}

void MdspEffects::updateReverbLengths() {
    const RevProfile& prof = kRevProfiles[params_.revType & 7u];
    for (int i = 0; i < kNumCombs; ++i) {
        combLenL_[i] = std::clamp(int(std::lround(kCombLenL[i] * prof.scale)), 64, int(combL_[i].size()));
        combLenR_[i] = std::clamp(int(std::lround(kCombLenR[i] * prof.scale)), 64, int(combR_[i].size()));
        if (combIdxL_[i] >= combLenL_[i]) combIdxL_[i] = 0;
        if (combIdxR_[i] >= combLenR_[i]) combIdxR_[i] = 0;
    }
    for (int i = 0; i < kNumAllp; ++i) {
        allpLenL_[i] = std::clamp(int(std::lround(kAllpLenL[i] * prof.scale)), 32, int(allpL_[i].size()));
        allpLenR_[i] = std::clamp(int(std::lround(kAllpLenR[i] * prof.scale)), 32, int(allpR_[i].size()));
        if (allpIdxL_[i] >= allpLenL_[i]) allpIdxL_[i] = 0;
        if (allpIdxR_[i] >= allpLenR_[i]) allpIdxR_[i] = 0;
    }
}

void MdspEffects::updateEqCoeffs() {
    setShelfCoeffs(eqLow_.b0, eqLow_.b1, eqLow_.b2, eqLow_.a1, eqLow_.a2,
                   freqFromIdx(params_.eqLowFreq), float(params_.eqLowGain), false);
    const float midQ = float(std::clamp<int>(params_.eqMidQ, 10, 120)) * 0.1f;
    setPeakingCoeffs(eqMid_.b0, eqMid_.b1, eqMid_.b2, eqMid_.a1, eqMid_.a2,
                     freqFromIdx(params_.eqMidFreq), float(params_.eqMidGain), midQ);
    setShelfCoeffs(eqHi_.b0, eqHi_.b1, eqHi_.b2, eqHi_.a1, eqHi_.a2,
                   freqFromIdx(params_.eqHiFreq), float(params_.eqHiGain), true);
}

void MdspEffects::setParams(const Params& p) {
    const bool revChanged = ((p.revType & 7u) != (params_.revType & 7u));
    const bool eqChanged  = (p.eqLowFreq != params_.eqLowFreq) || (p.eqLowGain != params_.eqLowGain)
                         || (p.eqMidFreq != params_.eqMidFreq) || (p.eqMidGain != params_.eqMidGain)
                         || (p.eqMidQ    != params_.eqMidQ)
                         || (p.eqHiFreq  != params_.eqHiFreq)  || (p.eqHiGain  != params_.eqHiGain);
    params_ = p;
    if (revChanged) updateReverbLengths();
    if (eqChanged)  updateEqCoeffs();
}

float MdspEffects::readInterp(const std::vector<float>& buf, int writeIdx, float delaySamples) {
    if (buf.empty()) return 0.0f;
    const int mask = int(buf.size()) - 1;
    const float sz = float(buf.size());
    float pos = float(writeIdx) - std::clamp(delaySamples, 0.0f, sz - 1.0f);
    if (pos < 0.0f) pos += sz;
    const int pi = int(pos);
    int i0 = pi & mask;
    int i1 = (i0 + 1) & mask;
    float frac = pos - float(pi);
    return buf[size_t(i0)] * (1.0f - frac) + buf[size_t(i1)] * frac;
}

static const std::array<float, 2048> kSin01Lut = [] {
    std::array<float, 2048> t{};
    for (size_t i = 0; i < 2048; ++i)
        t[i] = std::sin(kTwoPi * static_cast<float>(i) / 2048.0f);
    return t;
}();

inline float fastSin01(float ph01) noexcept {
    const float f = (ph01 - std::floor(ph01)) * 2048.0f;
    const int i0 = static_cast<int>(f) & 2047;
    const int i1 = (i0 + 1) & 2047;
    const float frac = f - std::floor(f);
    return kSin01Lut[static_cast<size_t>(i0)]
         + frac * (kSin01Lut[static_cast<size_t>(i1)] - kSin01Lut[static_cast<size_t>(i0)]);
}

inline float fastCos01(float ph01) noexcept {
    return fastSin01(ph01 + 0.25f);
}

inline float fastTanhF(float x) noexcept {
    const float a = std::abs(x);
    if (a <= 2.5f) {
        const float x2 = x * x;
        return x * (135135.0f + x2 * (17325.0f + x2 * (378.0f + x2)))
                 / (135135.0f + x2 * (62370.0f + x2 * (3150.0f + 28.0f * x2)));
    }
    if (a >= 9.0f)
        return x > 0.0f ? 1.0f : -1.0f;
    return std::tanh(x);
}

void MdspEffects::processSample(float dryL, float dryR, float& outL, float& outR) {
    if (!params_.enabled) {
        outL = dryL;
        outR = dryR;
        return;
    }

    float sigL = dryL;
    float sigR = dryR;

    // 1. Variation Effect (14 AN1x algorithms)
    if (params_.variType > 0 && params_.variWet > 0) {
        const float wet = std::clamp(float(params_.variWet) / 127.0f, 0.0f, 1.0f);
        const float rateHz = 0.15f + (std::min(159.0f, float(params_.variP1)) / 159.0f) * 6.0f;
        const float depth  = 0.15f + (std::min(100.0f, float(params_.variP2)) / 100.0f) * 0.85f;
        lfoPhase_ += rateHz / float(kSampleRate);
        if (lfoPhase_ >= 1.0f) lfoPhase_ -= 1.0f;

        float s0 = 0.0f, c0 = 1.0f, s1 = 0.0f, s2 = 0.0f;
        if (params_.variType <= 6) {
            constexpr float kSin120 = 0.86602540378443864676f;
            s0 = fastSin01(lfoPhase_);
            if (params_.variType == 1 || params_.variType == 2 || params_.variType == 4) {
                c0 = fastCos01(lfoPhase_);
                s1 = -0.5f * s0 + kSin120 * c0;
                s2 = -0.5f * s0 - kSin120 * c0;
            }
        }

        const bool usesModBuf = (params_.variType <= 4 || params_.variType == 7 || params_.variType == 8);
        if (usesModBuf) {
            const float fb = (params_.variType == 2 || params_.variType == 3)
                ? std::clamp(fbFromAn1x(params_.variP4), -0.68f, 0.68f) : 0.0f;
            modBufL_[size_t(modWriteIdx_)] = flushDenorm(sigL + modFbL_ * fb);
            modBufR_[size_t(modWriteIdx_)] = flushDenorm(sigR + modFbR_ * fb);
        }

        float fxL = sigL, fxR = sigR;
        const float msToSamp = float(kSampleRate) * 0.001f;
        bool additive = false;
        bool insertMix = false;

        switch (params_.variType) {
            case 1: // Chorus 1
            case 2: // Chorus 2
            case 4: { // Symphonic (3-phase ensemble)
                const float baseMs = (params_.variType == 4) ? 14.0f
                                   : (params_.variType == 2) ? 9.5f : 11.0f;
                const float modMs  = (params_.variType == 4) ? 5.0f * depth
                                   : (params_.variType == 2) ? 4.8f * depth : 4.0f * depth;
                float tapA = readInterp(modBufL_, modWriteIdx_, (baseMs + modMs * s0) * msToSamp);
                float tapB = readInterp(modBufR_, modWriteIdx_, (baseMs + modMs * s1) * msToSamp);
                float tapC = readInterp(modBufL_, modWriteIdx_, (baseMs + modMs * s2) * msToSamp);
                fxL = 0.6f * tapA + 0.4f * tapC;
                fxR = 0.6f * tapB + 0.4f * tapC;
                if (params_.variType == 2) { modFbL_ = fxL; modFbR_ = fxR; }
                break;
            }
            case 3: { // Flanger
                float dL = (2.5f + 2.0f * depth * (0.5f + 0.5f * s0)) * msToSamp;
                float dR = (2.5f + 2.0f * depth * (0.5f + 0.5f * (-s0))) * msToSamp;
                fxL = readInterp(modBufL_, modWriteIdx_, dL);
                fxR = readInterp(modBufR_, modWriteIdx_, dR);
                modFbL_ = fxL;
                modFbR_ = fxR;
                break;
            }
            case 5: { // 4-stage stereo phaser with feedback
                const float fb = std::clamp(fbFromAn1x(params_.variP4), -0.72f, 0.72f);
                const float apCoef = 0.25f + 0.65f * (0.5f + 0.5f * s0) * depth;
                float xL = flushDenorm(sigL + phaserFbL_ * fb);
                float xR = flushDenorm(sigR + phaserFbR_ * fb);
                for (int st = 0; st < 4; ++st) {
                    float yL = -apCoef * xL + phaserAp_[st][0];
                    phaserAp_[st][0] = flushDenorm(xL + apCoef * yL);
                    xL = yL;
                    float yR = -apCoef * xR + phaserAp_[st][1];
                    phaserAp_[st][1] = flushDenorm(xR + apCoef * yR);
                    xR = yR;
                }
                phaserFbL_ = xL;
                phaserFbR_ = xR;
                fxL = 0.5f * (sigL + xL);
                fxR = 0.5f * (sigR + xR);
                break;
            }
            case 6: { // Auto Pan
                const float pan = 0.5f + 0.45f * depth * s0;
                fxL = sigL * (1.0f - pan) * 1.414f;
                fxR = sigR * pan * 1.414f;
                insertMix = true;
                break;
            }
            case 7: { // Rotary Speaker (dual-speed horn/woofer crossover + Doppler)
                rotHornPhase_ += (0.8f + (std::min(159.0f, float(params_.variP1)) / 159.0f) * 7.2f) / float(kSampleRate);
                rotDrumPhase_ += (0.3f + (std::min(159.0f, float(params_.variP1)) / 159.0f) * 2.5f) / float(kSampleRate);
                if (rotHornPhase_ >= 1.0f) rotHornPhase_ -= 1.0f;
                if (rotDrumPhase_ >= 1.0f) rotDrumPhase_ -= 1.0f;
                const float hSin = fastSin01(rotHornPhase_);
                const float hCos = fastCos01(rotHornPhase_);
                const float dSin = fastSin01(rotDrumPhase_);
                const float dCos = fastCos01(rotDrumPhase_);
                constexpr float aXover = 0.108f; // ~800 Hz @ 44.1 kHz
                rotLpL_ = flushDenorm(rotLpL_ + aXover * (sigL - rotLpL_));
                rotLpR_ = flushDenorm(rotLpR_ + aXover * (sigR - rotLpR_));
                const float dopL = readInterp(modBufL_, modWriteIdx_, (2.2f + 1.4f * hSin) * msToSamp);
                const float dopR = readInterp(modBufR_, modWriteIdx_, (2.2f + 1.4f * hCos) * msToSamp);
                const float hornL = (dopL - rotLpL_) * (0.65f + 0.35f * hSin);
                const float hornR = (dopR - rotLpR_) * (0.65f + 0.35f * hCos);
                const float drumL = rotLpL_ * (0.75f + 0.25f * dSin);
                const float drumR = rotLpR_ * (0.75f + 0.25f * dCos);
                fxL = drumL + hornL;
                fxR = drumR + hornR;
                insertMix = true;
                break;
            }
            case 8: { // Pitch Change (dual-tap Hann-windowed granular pitch shifter)
                constexpr float kWin = 1024.0f;
                if (params_.variP1 != cachedPitchP1_ || params_.variP2 != cachedPitchP2_) {
                    cachedPitchP1_ = params_.variP1;
                    cachedPitchP2_ = params_.variP2;
                    const float semi = float(std::clamp<int>(params_.variP1, 0, 48) - 24);
                    const float fine = float(std::clamp<int>(params_.variP2, 0, 100) - 50) * 0.01f;
                    cachedPitchRatio_ = std::pow(2.0f, (semi + fine) / 12.0f);
                }
                const float ratio = cachedPitchRatio_;
                pitchPhase_ += (1.0f - ratio) / kWin;
                pitchPhase_ -= std::floor(pitchPhase_);
                const float pB = pitchPhase_ + 0.5f - std::floor(pitchPhase_ + 0.5f);
                const float wA = 0.5f * (1.0f - fastCos01(pitchPhase_));
                const float wB = 1.0f - wA;
                const float dA = 16.0f + pitchPhase_ * kWin;
                const float dB = 16.0f + pB * kWin;
                fxL = wA * readInterp(modBufL_, modWriteIdx_, dA) + wB * readInterp(modBufL_, modWriteIdx_, dB);
                fxR = wA * readInterp(modBufR_, modWriteIdx_, dA) + wB * readInterp(modBufR_, modWriteIdx_, dB);
                break;
            }
            case 9: { // Aural Exciter (HPF + harmonic saturation added back)
                const float fc = freqFromIdx(std::clamp<int>(params_.variP1, 28, 58));
                const float aHp = std::clamp(kTwoPi * fc / float(kSampleRate), 0.02f, 0.85f);
                excHpL_ = flushDenorm(excHpL_ + aHp * (sigL - excHpL_));
                excHpR_ = flushDenorm(excHpR_ + aHp * (sigR - excHpR_));
                const float drive = 1.0f + (std::min(100.0f, float(params_.variP2)) / 100.0f) * 6.0f;
                const float hL = sigL - excHpL_;
                const float hR = sigR - excHpR_;
                sigL += fastTanhF(hL * drive) * wet * 0.45f;
                sigR += fastTanhF(hR * drive) * wet * 0.45f;
                additive = true;
                break;
            }
            case 10: { // Compressor (stereo-linked peak follower)
                if (params_.variP1 != cachedCompP1_ || params_.variP2 != cachedCompP2_) {
                    cachedCompP1_ = params_.variP1;
                    cachedCompP2_ = params_.variP2;
                    const float attMs = 0.3f + (std::min(19.0f, float(params_.variP1)) / 19.0f) * 39.7f;
                    const float relMs = 30.0f + (std::min(15.0f, float(params_.variP2)) / 15.0f) * 570.0f;
                    cachedCompAttC_ = std::exp(-1.0f / (attMs * msToSamp));
                    cachedCompRelC_ = std::exp(-1.0f / (relMs * msToSamp));
                }
                const float pk = std::max(std::fabs(sigL), std::fabs(sigR));
                const float c = (pk > compEnv_) ? cachedCompAttC_ : cachedCompRelC_;
                compEnv_ = flushDenorm(c * compEnv_ + (1.0f - c) * pk);
                const float thrDb = float(std::clamp<int>(params_.variP3, 0, 42) - 48);
                const float ratio = kCompRatios[std::min<uint16_t>(params_.variP4, 7u)];
                float gain = 1.0f;
                if (compEnv_ > 1e-5f) {
                    const float envDb = 20.0f * std::log10(compEnv_);
                    if (envDb > thrDb) {
                        const float grDb = (thrDb - envDb) * (1.0f - 1.0f / ratio);
                        gain = std::pow(10.0f, grDb / 20.0f);
                    }
                }
                const float makeup = (params_.variP5 > 0)
                    ? std::clamp(float(params_.variP5) / 100.0f, 0.2f, 1.5f) : 1.0f;
                fxL = sigL * gain * makeup;
                fxR = sigR * gain * makeup;
                insertMix = true;
                break;
            }
            case 11: { // Auto Wah (envelope-following resonant SVF BPF)
                const float pk = std::max(std::fabs(sigL), std::fabs(sigR));
                const float c = (pk > wahEnv_) ? 0.992f : 0.9993f;
                wahEnv_ = flushDenorm(c * wahEnv_ + (1.0f - c) * pk);
                const float baseHz = 220.0f + (std::min(39.0f, float(params_.variP2)) / 39.0f) * 1800.0f;
                const float sens   = std::min(100.0f, float(params_.variP1)) / 100.0f;
                const float fc = std::clamp(baseHz + wahEnv_ * sens * 4200.0f, 120.0f, 9000.0f);
                const float f = std::min(2.0f * std::sin(kPi * fc / float(kSampleRate)), 0.72f);
                const float q = 0.16f + (1.0f - std::min(100.0f, float(params_.variP3)) / 100.0f) * 0.44f;
                float* inP[2] = { &sigL, &sigR };
                float* outP[2] = { &fxL, &fxR };
                for (int ch = 0; ch < 2; ++ch) {
                    const float hp = *inP[ch] - wahLp_[ch] - q * wahBp_[ch];
                    wahBp_[ch] = flushDenorm(wahBp_[ch] + f * hp);
                    wahLp_[ch] = flushDenorm(wahLp_[ch] + f * wahBp_[ch]);
                    *outP[ch] = 0.25f * (*inP[ch]) + 1.4f * wahBp_[ch];
                }
                insertMix = true;
                break;
            }
            case 12: { // Distortion (aggressive clip)
                const float dNorm = std::min(100.0f, float(params_.variP1)) / 100.0f;
                const float drive = 3.0f + dNorm * 18.0f;
                const float outG  = std::clamp(float(params_.variOut) / 100.0f, 0.0f, 1.0f) * 0.65f;
                fxL = std::clamp(fastTanhF(sigL * drive) * 1.15f, -0.85f, 0.85f) * outG;
                fxR = std::clamp(fastTanhF(sigR * drive) * 1.15f, -0.85f, 0.85f) * outG;
                insertMix = true;
                break;
            }
            case 13: { // Overdrive (warm asymmetric saturation + mild LP)
                const float dNorm = std::min(100.0f, float(params_.variP1)) / 100.0f;
                const float drive = 1.6f + dNorm * 6.5f;
                const float outG  = std::clamp(float(params_.variOut) / 100.0f, 0.0f, 1.0f) * 0.72f;
                const float shL = fastTanhF(sigL * drive + 0.08f * sigL * sigL * drive) * outG;
                const float shR = fastTanhF(sigR * drive + 0.08f * sigR * sigR * drive) * outG;
                constexpr float aWarm = 0.45f; // ~4.2 kHz
                drvLp_[0][0] = flushDenorm(drvLp_[0][0] + aWarm * (shL - drvLp_[0][0]));
                drvLp_[1][0] = flushDenorm(drvLp_[1][0] + aWarm * (shR - drvLp_[1][0]));
                fxL = drvLp_[0][0];
                fxR = drvLp_[1][0];
                insertMix = true;
                break;
            }
            case 14: { // Amp Simulator (triode saturation + 2-pole cabinet LPF)
                const float dNorm = std::min(100.0f, float(params_.variP1)) / 100.0f;
                const float drive = 2.0f + dNorm * 9.0f;
                const float outG  = std::clamp(float(params_.variOut) / 100.0f, 0.0f, 1.0f) * 0.72f;
                const int lpfIdx  = (params_.variP3 >= 34 && params_.variP3 <= 60) ? int(params_.variP3) : 44;
                const float aCab  = std::clamp(kTwoPi * freqFromIdx(lpfIdx) / float(kSampleRate), 0.08f, 0.75f);
                const float shL = fastTanhF(sigL * drive + 0.12f * sigL * sigL * drive) * outG;
                const float shR = fastTanhF(sigR * drive + 0.12f * sigR * sigR * drive) * outG;
                drvLp_[0][0] = flushDenorm(drvLp_[0][0] + aCab * (shL - drvLp_[0][0]));
                drvLp_[0][1] = flushDenorm(drvLp_[0][1] + aCab * (drvLp_[0][0] - drvLp_[0][1]));
                drvLp_[1][0] = flushDenorm(drvLp_[1][0] + aCab * (shR - drvLp_[1][0]));
                drvLp_[1][1] = flushDenorm(drvLp_[1][1] + aCab * (drvLp_[1][0] - drvLp_[1][1]));
                fxL = drvLp_[0][1];
                fxR = drvLp_[1][1];
                insertMix = true;
                break;
            }
            default:
                break;
        }

        if (!additive) {
            if (insertMix) {
                sigL = sigL * (1.0f - wet) + fxL * wet;
                sigR = sigR * (1.0f - wet) + fxR * wet;
            } else {
                sigL = sigL * (1.0f - wet * 0.5f) + fxL * wet * 0.7f;
                sigR = sigR * (1.0f - wet * 0.5f) + fxR * wet * 0.7f;
            }
        }
        modWriteIdx_ = (modWriteIdx_ + 1) & (int(modBufL_.size()) - 1);
    }

    // 2. Stereo Delay (0=LCR, 1=L/R, 2=Echo, 3=Cross, 4=Tempo); fxConnect==3 is d-off
    float dlyOutL = 0.0f, dlyOutR = 0.0f;
    const bool delayActive = (params_.delayLvl > 0 && params_.fxConnect != 3u);
    if (delayActive) {
        const float maxD = float(dlyBufL_.size() - 2);
        const float fbL = fbFromAn1x(params_.delayFb);
        const float fbR = fbFromAn1x(params_.delayFbR);
        const float lvl = (std::min(127.0f, float(params_.delayLvl)) / 127.0f) * 0.65f;

        float dL = 0.0f, dR = 0.0f;
        if (params_.delayType == 4u) {
            const float baseMs = kTempoBeats[std::min<uint16_t>(params_.delayTime, 10u)] * 500.0f; // 120 BPM
            const float diffL  = (float(std::clamp<int>(params_.delayTimeC, 44, 84)) - 64.0f) * 0.01f;
            const float diffR  = (float(std::clamp<int>(params_.delayTimeR, 44, 84)) - 64.0f) * 0.01f;
            dL = clampDelaySamples(baseMs * (1.0f + diffL), maxD);
            dR = clampDelaySamples(baseMs * (1.0f + diffR), maxD);
        } else {
            dL = clampDelaySamples(float(std::min<uint16_t>(params_.delayTime,  6599u)) * 0.1f, maxD);
            dR = clampDelaySamples(float(std::min<uint16_t>(params_.delayTimeR, 6599u)) * 0.1f, maxD);
        }

        const float tapL = readInterp(dlyBufL_, dlyWriteIdx_, dL);
        const float tapR = readInterp(dlyBufR_, dlyWriteIdx_, dR);
        const float lpAlpha = (params_.delayType == 2u) ? 0.25f : 0.35f;
        dlyLpL_ = flushDenorm(dlyLpL_ + lpAlpha * (tapL - dlyLpL_));
        dlyLpR_ = flushDenorm(dlyLpR_ + lpAlpha * (tapR - dlyLpR_));

        float tapC = 0.0f;
        if (params_.delayType == 0u && params_.delayCenterLvl > 0u) {
            const float dC = clampDelaySamples(float(std::min<uint16_t>(params_.delayTimeC, 6599u)) * 0.1f, maxD);
            const float cGain = float(std::min<uint8_t>(params_.delayCenterLvl, 100u)) * 0.01f;
            tapC = 0.5f * (readInterp(dlyBufL_, dlyWriteIdx_, dC) + readInterp(dlyBufR_, dlyWriteIdx_, dC)) * cGain;
        }

        if (params_.delayType == 3u) {
            dlyBufL_[size_t(dlyWriteIdx_)] = flushDenorm(sigL + dlyLpR_ * fbR);
            dlyBufR_[size_t(dlyWriteIdx_)] = flushDenorm(sigR + dlyLpL_ * fbL);
        } else if (params_.delayType == 2u) {
            dlyBufL_[size_t(dlyWriteIdx_)] = flushDenorm(sigL + dlyLpL_ * fbL);
            dlyBufR_[size_t(dlyWriteIdx_)] = flushDenorm(sigR + dlyLpR_ * fbR);
        } else {
            dlyBufL_[size_t(dlyWriteIdx_)] = flushDenorm(sigL + dlyLpL_ * fbL);
            dlyBufR_[size_t(dlyWriteIdx_)] = flushDenorm(sigR + dlyLpR_ * fbL);
        }
        dlyWriteIdx_ = (dlyWriteIdx_ + 1) & (int(dlyBufL_.size()) - 1);
        dlyDirtyCount_ = int(dlyBufL_.size());

        dlyOutL = (dlyLpL_ + tapC) * lvl;
        dlyOutR = (dlyLpR_ + tapC) * lvl;
    } else if (dlyDirtyCount_ > 0) {
        dlyBufL_[size_t(dlyWriteIdx_)] = 0.0f;
        dlyBufR_[size_t(dlyWriteIdx_)] = 0.0f;
        dlyWriteIdx_ = (dlyWriteIdx_ + 1) & (int(dlyBufL_.size()) - 1);
        --dlyDirtyCount_;
    }

    // 3. Algorithmic Stereo Reverb (Hall 1..3 / Room 1..2 / Stage 1..2 / Plate); fxConnect==2 is r-off
    float revOutL = 0.0f, revOutR = 0.0f;
    if (params_.revLvl > 0 && params_.fxConnect != 2u) {
        const RevProfile& prof = kRevProfiles[params_.revType & 7u];
        const float rtNorm = std::min(69.0f, float(params_.revTime)) / 69.0f;
        const float rt = std::clamp(prof.rtBase + rtNorm * prof.rtRange, 0.0f, 0.96f);
        const float damp = prof.damp;
        // Hardware Connect (+0x2F): 0=Serial (Delay->Reverb), 1=Parallel (dry->Reverb only)
        const float dlySend = (params_.fxConnect == 0u) ? 0.5f * (dlyOutL + dlyOutR) : 0.0f;
        const float monoIn = 0.5f * (sigL + sigR) + dlySend;
        float sumL = 0.0f, sumR = 0.0f;

        for (int i = 0; i < kNumCombs; ++i) {
            float oL = combL_[i][size_t(combIdxL_[i])];
            combLpL_[i] = flushDenorm(oL * (1.0f - damp) + combLpL_[i] * damp);
            combL_[i][size_t(combIdxL_[i])] = flushDenorm(monoIn + combLpL_[i] * rt);
            if (++combIdxL_[i] >= combLenL_[i]) combIdxL_[i] = 0;
            sumL += oL;

            float oR = combR_[i][size_t(combIdxR_[i])];
            combLpR_[i] = flushDenorm(oR * (1.0f - damp) + combLpR_[i] * damp);
            combR_[i][size_t(combIdxR_[i])] = flushDenorm(monoIn + combLpR_[i] * rt);
            if (++combIdxR_[i] >= combLenR_[i]) combIdxR_[i] = 0;
            sumR += oR;
        }
        sumL *= 0.25f;
        sumR *= 0.25f;

        for (int i = 0; i < kNumAllp; ++i) {
            constexpr float g = 0.5f;
            float bL = allpL_[i][size_t(allpIdxL_[i])];
            float vL = flushDenorm(sumL + bL * g);
            float yL = bL - vL * g;
            allpL_[i][size_t(allpIdxL_[i])] = vL;
            if (++allpIdxL_[i] >= allpLenL_[i]) allpIdxL_[i] = 0;
            sumL = yL;

            float bR = allpR_[i][size_t(allpIdxR_[i])];
            float vR = flushDenorm(sumR + bR * g);
            float yR = bR - vR * g;
            allpR_[i][size_t(allpIdxR_[i])] = vR;
            if (++allpIdxR_[i] >= allpLenR_[i]) allpIdxR_[i] = 0;
            sumR = yR;
        }

        const float lvl = (std::min(127.0f, float(params_.revLvl)) / 127.0f) * 0.55f;
        revOutL = sumL * lvl;
        revOutR = sumR * lvl;
    }

    // 4. Sum Dry + Delay + Reverb + 3-Band Parametric EQ (RBJ Biquads)
    float mixL = sigL + dlyOutL + revOutL;
    float mixR = sigR + dlyOutR + revOutR;

    if (params_.eqLowGain != 0) {
        mixL = eqLow_.process(0, mixL);
        mixR = eqLow_.process(1, mixR);
    }
    if (params_.eqMidGain != 0) {
        mixL = eqMid_.process(0, mixL);
        mixR = eqMid_.process(1, mixR);
    }
    if (params_.eqHiGain != 0) {
        mixL = eqHi_.process(0, mixL);
        mixR = eqHi_.process(1, mixR);
    }

    outL = mixL;
    outR = mixR;
}

} // namespace openan1x
