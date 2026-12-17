/* SPDX-License-Identifier: MPL-2.0 */
#include "MdspEffects.h"
#include <algorithm>
#include <cmath>

namespace openan1x {

namespace {
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr int kCombLenL[4] = { 1687, 1901, 2111, 2347 };
constexpr int kCombLenR[4] = { 1723, 1949, 2153, 2389 };
constexpr int kAllpLenL[2] = { 347, 113 };
constexpr int kAllpLenR[2] = { 373, 127 };
} // namespace

MdspEffects::MdspEffects() {
    modBufL_.assign(4096, 0.0f);
    modBufR_.assign(4096, 0.0f);
    dlyBufL_.assign(65536, 0.0f);
    dlyBufR_.assign(65536, 0.0f);
    for (int i = 0; i < kNumCombs; ++i) {
        combL_[i].assign(size_t(kCombLenL[i]), 0.0f);
        combR_[i].assign(size_t(kCombLenR[i]), 0.0f);
    }
    for (int i = 0; i < kNumAllp; ++i) {
        allpL_[i].assign(size_t(kAllpLenL[i]), 0.0f);
        allpR_[i].assign(size_t(kAllpLenR[i]), 0.0f);
    }
    reset();
}

void MdspEffects::clearAudioState() {
    std::fill(modBufL_.begin(), modBufL_.end(), 0.0f);
    std::fill(modBufR_.begin(), modBufR_.end(), 0.0f);
    modWriteIdx_ = 0;
    for (int i = 0; i < 4; ++i) { phaserAp_[i][0] = phaserAp_[i][1] = 0.0f; }

    std::fill(dlyBufL_.begin(), dlyBufL_.end(), 0.0f);
    std::fill(dlyBufR_.begin(), dlyBufR_.end(), 0.0f);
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
    for (int c = 0; c < 2; ++c) {
        eqLowState_[c][0] = eqLowState_[c][1] = 0.0f;
        eqHiState_[c][0]  = eqHiState_[c][1]  = 0.0f;
    }
}

void MdspEffects::reset() {
    addrLatch_ = 0;
    regs_.fill(0);
    mixTable_.fill(0);
    coefTable_.fill(0);
    writeCount_ = 0;
    params_ = Params{};
    lfoPhase_ = 0.0f;
    clearAudioState();
    lowGainLin_ = midGainLin_ = hiGainLin_ = 1.0f;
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

void MdspEffects::setParams(const Params& p) {
    const bool eqChanged = (p.eqLowGain != params_.eqLowGain)
                        || (p.eqMidGain != params_.eqMidGain)
                        || (p.eqHiGain  != params_.eqHiGain);
    params_ = p;
    if (eqChanged) {
        lowGainLin_ = std::pow(10.0f, std::clamp(int(p.eqLowGain), -12, 12) / 20.0f);
        midGainLin_ = std::pow(10.0f, std::clamp(int(p.eqMidGain), -12, 12) / 20.0f);
        hiGainLin_  = std::pow(10.0f, std::clamp(int(p.eqHiGain),  -12, 12) / 20.0f);
    }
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

void MdspEffects::processSample(float dryL, float dryR, float& outL, float& outR) {
    if (!params_.enabled) {
        outL = dryL;
        outR = dryR;
        return;
    }

    float sigL = dryL;
    float sigR = dryR;

    // 1. Variation Effect (Chorus / Flanger / Symphonic / Phaser / AutoPan / Overdrive)
    if (params_.variType > 0 && params_.variWet > 0) {
        const float wet = std::clamp(float(params_.variWet) / 127.0f, 0.0f, 1.0f);
        const float rateHz = 0.15f + (std::min(127.0f, float(params_.variP1)) / 127.0f) * 4.5f;
        const float depth  = 0.15f + (std::min(127.0f, float(params_.variP2)) / 127.0f) * 0.85f;
        lfoPhase_ += rateHz / float(kSampleRate);
        if (lfoPhase_ >= 1.0f) lfoPhase_ -= 1.0f;

        float s0 = 0.0f, s1 = 0.0f, s2 = 0.0f;
        if (params_.variType <= 7) {
            constexpr float kSin120 = 0.86602540378443864676f;
            s0 = std::sin(kTwoPi * lfoPhase_);
            if (params_.variType == 1 || params_.variType == 2 || params_.variType == 4) {
                const float c0 = std::cos(kTwoPi * lfoPhase_);
                s1 = -0.5f * s0 + kSin120 * c0;
                s2 = -0.5f * s0 - kSin120 * c0;
            }
        }

        if (params_.variType <= 4) {
            modBufL_[size_t(modWriteIdx_)] = sigL;
            modBufR_[size_t(modWriteIdx_)] = sigR;
        }

        float fxL = sigL, fxR = sigR;
        const float msToSamp = float(kSampleRate) * 0.001f;
        if (params_.variType == 1 || params_.variType == 2 || params_.variType == 4) {
            // Chorus 1/2 & Yamaha Symphonic (3-phase stereo ensemble)
            float baseMs = (params_.variType == 4) ? 14.0f : 11.0f;
            float modMs  = (params_.variType == 4) ? 5.0f * depth : 4.0f * depth;
            float tapA = readInterp(modBufL_, modWriteIdx_, (baseMs + modMs * s0) * msToSamp);
            float tapB = readInterp(modBufR_, modWriteIdx_, (baseMs + modMs * s1) * msToSamp);
            float tapC = readInterp(modBufL_, modWriteIdx_, (baseMs + modMs * s2) * msToSamp);
            fxL = 0.6f * tapA + 0.4f * tapC;
            fxR = 0.6f * tapB + 0.4f * tapC;
        } else if (params_.variType == 3) {
            // Flanger
            float dL = (2.5f + 2.0f * depth * (0.5f + 0.5f * s0)) * msToSamp;
            float dR = (2.5f + 2.0f * depth * (0.5f + 0.5f * (-s0))) * msToSamp;
            fxL = readInterp(modBufL_, modWriteIdx_, dL);
            fxR = readInterp(modBufR_, modWriteIdx_, dR);
        } else if (params_.variType == 5) {
            // 4-stage stereo phaser
            float apCoef = 0.25f + 0.65f * (0.5f + 0.5f * s0) * depth;
            float xL = sigL, xR = sigR;
            for (int st = 0; st < 4; ++st) {
                float yL = -apCoef * xL + phaserAp_[st][0];
                phaserAp_[st][0] = xL + apCoef * yL;
                if (phaserAp_[st][0] > -1e-20f && phaserAp_[st][0] < 1e-20f) phaserAp_[st][0] = 0.0f;
                xL = yL;
                float yR = -apCoef * xR + phaserAp_[st][1];
                phaserAp_[st][1] = xR + apCoef * yR;
                if (phaserAp_[st][1] > -1e-20f && phaserAp_[st][1] < 1e-20f) phaserAp_[st][1] = 0.0f;
                xR = yR;
            }
            fxL = 0.5f * (sigL + xL);
            fxR = 0.5f * (sigR + xR);
        } else if (params_.variType == 6 || params_.variType == 7) {
            // Auto Pan / Rotary
            float pan = 0.5f + 0.45f * depth * s0;
            fxL = sigL * (1.0f - pan) * 1.4f;
            fxR = sigR * pan * 1.4f;
        } else if (params_.variType >= 12) {
            // Distortion / Overdrive / Amp Simulator
            float drive = 1.5f + (float(params_.variP1) / 127.0f) * 10.0f;
            fxL = std::tanh(sigL * drive) * 0.7f;
            fxR = std::tanh(sigR * drive) * 0.7f;
        }

        sigL = sigL * (1.0f - wet * 0.5f) + fxL * wet * 0.7f;
        sigR = sigR * (1.0f - wet * 0.5f) + fxR * wet * 0.7f;
        modWriteIdx_ = (modWriteIdx_ + 1) & (int(modBufL_.size()) - 1);
    }

    // 2. Stereo Delay (LCR / L/R / Echo / Cross)
    float dlyOutL = 0.0f, dlyOutR = 0.0f;
    if (params_.delayLvl > 0) {
        float timeSec = 0.04f + (std::min(127.0f, float(params_.delayTime)) / 127.0f) * 0.65f;
        float dL = std::clamp(timeSec * float(kSampleRate), 64.0f, 60000.0f);
        float dR = std::clamp(timeSec * 0.75f * float(kSampleRate), 64.0f, 60000.0f);
        float fb = std::clamp((std::min(127.0f, float(params_.delayFb)) - 64.0f) / 72.0f, -0.78f, 0.78f);
        float lvl = (std::min(127.0f, float(params_.delayLvl)) / 127.0f) * 0.65f;

        float tapL = readInterp(dlyBufL_, dlyWriteIdx_, dL);
        float tapR = readInterp(dlyBufR_, dlyWriteIdx_, dR);
        dlyLpL_ += 0.35f * (tapL - dlyLpL_);
        dlyLpR_ += 0.35f * (tapR - dlyLpR_);
        if (dlyLpL_ > -1e-20f && dlyLpL_ < 1e-20f) dlyLpL_ = 0.0f;
        if (dlyLpR_ > -1e-20f && dlyLpR_ < 1e-20f) dlyLpR_ = 0.0f;

        bool cross = (params_.delayType == 3);
        dlyBufL_[size_t(dlyWriteIdx_)] = sigL + (cross ? dlyLpR_ : dlyLpL_) * fb;
        dlyBufR_[size_t(dlyWriteIdx_)] = sigR + (cross ? dlyLpL_ : dlyLpR_) * fb;
        dlyWriteIdx_ = (dlyWriteIdx_ + 1) & (int(dlyBufL_.size()) - 1);

        dlyOutL = dlyLpL_ * lvl;
        dlyOutR = dlyLpR_ * lvl;
    } else {
        dlyBufL_[size_t(dlyWriteIdx_)] = 0.0f;
        dlyBufR_[size_t(dlyWriteIdx_)] = 0.0f;
        dlyWriteIdx_ = (dlyWriteIdx_ + 1) & (int(dlyBufL_.size()) - 1);
    }

    // 3. Algorithmic Stereo Reverb (Hall / Room / Stage / Plate)
    float revOutL = 0.0f, revOutR = 0.0f;
    if (params_.revLvl > 0) {
        const float rt = std::clamp(0.68f + (std::min(127.0f, float(params_.revTime)) / 127.0f) * 0.25f, 0.0f, 0.96f);
        const float damp = 0.28f;
        const float monoIn = 0.5f * (sigL + sigR) + 0.25f * (dlyOutL + dlyOutR);
        float sumL = 0.0f, sumR = 0.0f;

        for (int i = 0; i < kNumCombs; ++i) {
            float oL = combL_[i][size_t(combIdxL_[i])];
            combLpL_[i] = oL * (1.0f - damp) + combLpL_[i] * damp;
            if (combLpL_[i] > -1e-20f && combLpL_[i] < 1e-20f) combLpL_[i] = 0.0f;
            combL_[i][size_t(combIdxL_[i])] = monoIn + combLpL_[i] * rt;
            if (++combIdxL_[i] >= kCombLenL[i]) combIdxL_[i] = 0;
            sumL += oL;

            float oR = combR_[i][size_t(combIdxR_[i])];
            combLpR_[i] = oR * (1.0f - damp) + combLpR_[i] * damp;
            if (combLpR_[i] > -1e-20f && combLpR_[i] < 1e-20f) combLpR_[i] = 0.0f;
            combR_[i][size_t(combIdxR_[i])] = monoIn + combLpR_[i] * rt;
            if (++combIdxR_[i] >= kCombLenR[i]) combIdxR_[i] = 0;
            sumR += oR;
        }
        sumL *= 0.25f;
        sumR *= 0.25f;

        for (int i = 0; i < kNumAllp; ++i) {
            constexpr float g = 0.5f;
            float bL = allpL_[i][size_t(allpIdxL_[i])];
            float vL = sumL + bL * g;
            if (vL > -1e-20f && vL < 1e-20f) vL = 0.0f;
            float yL = bL - vL * g;
            allpL_[i][size_t(allpIdxL_[i])] = vL;
            if (++allpIdxL_[i] >= kAllpLenL[i]) allpIdxL_[i] = 0;
            sumL = yL;

            float bR = allpR_[i][size_t(allpIdxR_[i])];
            float vR = sumR + bR * g;
            if (vR > -1e-20f && vR < 1e-20f) vR = 0.0f;
            float yR = bR - vR * g;
            allpR_[i][size_t(allpIdxR_[i])] = vR;
            if (++allpIdxR_[i] >= kAllpLenR[i]) allpIdxR_[i] = 0;
            sumR = yR;
        }

        const float lvl = (std::min(127.0f, float(params_.revLvl)) / 127.0f) * 0.55f;
        revOutL = sumL * lvl;
        revOutR = sumR * lvl;
    }

    // 4. Sum Dry + Delay + Reverb + Gentle 3-Band Tone Shaping
    float mixL = sigL + dlyOutL + revOutL;
    float mixR = sigR + dlyOutR + revOutR;

    if (params_.eqLowGain != 0 || params_.eqMidGain != 0 || params_.eqHiGain != 0) {
        // Simple 1-pole crossover (~250 Hz low, ~3.5 kHz high)
        constexpr float aLow = 0.032f;
        constexpr float aHi  = 0.36f;
        float* inPair[2] = { &mixL, &mixR };
        for (int c = 0; c < 2; ++c) {
            float x = *inPair[c];
            eqLowState_[c][0] += aLow * (x - eqLowState_[c][0]);
            eqHiState_[c][0]  += aHi  * (x - eqHiState_[c][0]);
            if (eqLowState_[c][0] > -1e-20f && eqLowState_[c][0] < 1e-20f) eqLowState_[c][0] = 0.0f;
            if (eqHiState_[c][0]  > -1e-20f && eqHiState_[c][0]  < 1e-20f) eqHiState_[c][0]  = 0.0f;
            float low = eqLowState_[c][0];
            float hi  = x - eqHiState_[c][0];
            float mid = x - low - hi;
            *inPair[c] = low * lowGainLin_ + mid * midGainLin_ + hi * hiGainLin_;
        }
    }

    outL = mixL;
    outR = mixR;
}

} // namespace openan1x
