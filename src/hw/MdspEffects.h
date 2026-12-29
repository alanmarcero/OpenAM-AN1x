/* SPDX-License-Identifier: MPL-2.0 */
#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace openan1x {

// YSS233-F ("MDSP") Effects DSP @ 0x400000..0x400031.
// Emulates the hardware bus register interface for the AN1x H8/3002 firmware and renders
// the AN1x stereo effects chain (Variation Effect, Stereo Delay, Reverb, and 3-Band EQ)
// at the native 48 kHz internal clock.
class MdspEffects {
public:
    static constexpr double kSampleRate = 44100.0;

    // Live high-level effect parameters read from AN1x active voice common memory
    struct Params {
        uint8_t  variType       = 0;   // 0=Thru, 1=Chorus1, 2=Chorus2, 3=Flanger, 4=Symphonic, 5=Phaser, 6=AutoPan, 7=Rotary, 8=Pitch, 9=Exciter, 10=Comp, 11=Wah, 12=Dist, 13=Overdrive, 14=AmpSim
        uint8_t  variWet        = 0;   // 0..127 (Dry/Wet)
        uint16_t variP1         = 40;  // Raw 14-bit P1 (algorithm-dependent)
        uint16_t variP2         = 40;  // Raw 14-bit P2 (algorithm-dependent)
        uint16_t variP3         = 0;   // Raw 14-bit P3 (algorithm-dependent)
        uint16_t variP4         = 0;   // Raw 14-bit P4 (algorithm-dependent)
        uint16_t variP5         = 0;   // Raw 14-bit P5 (algorithm-dependent)
        uint8_t  variOut        = 100; // Out Level 0..100 (Dist/Overdrive/AmpSim)
        uint8_t  fxConnect      = 0;   // Hardware +0x2F: 0=Serial (Dly->Rev), 1=Parallel, 2=RevOff, 3=DlyOff
        uint8_t  delayType      = 0;   // 0=LCR, 1=L/R, 2=Echo, 3=Cross, 4=Tempo
        uint16_t delayTime      = 400; // Primary/L delay DP[0] (0..6599 in 0.1 ms; note div 0..10 for Tempo)
        uint16_t delayTimeR     = 400; // R delay (0.1 ms) or Rch Diff (44..84) for Tempo
        uint16_t delayTimeC     = 400; // C delay (0.1 ms, LCR) or Lch Diff (44..84) for Tempo
        uint8_t  delayCenterLvl = 0;   // LCR Center tap level DP[3] (0..100)
        uint8_t  delayFb        = 99;  // Primary/L FB (0..198, 99 = 0%)
        uint8_t  delayFbR       = 99;  // R FB for Echo/Cross (0..198, 99 = 0%)
        uint8_t  delayLvl       = 0;   // Return level 0..127
        uint8_t  revType        = 0;   // 0=Hall1, 1=Hall2, 2=Hall3, 3=Room1, 4=Room2, 5=Stage1, 6=Stage2, 7=Plate
        uint8_t  revTime        = 25;  // RP[0] (0..69)
        uint8_t  revLvl         = 0;   // Return level 0..127
        uint8_t  eqLowFreq      = 20;  // +0x28 index into AN1x 20 Hz..20 kHz table (20 = 200 Hz)
        int8_t   eqLowGain      = 0;   // -12..+12 dB
        uint8_t  eqMidFreq      = 34;  // +0x2A index (34 = 1.0 kHz)
        int8_t   eqMidGain      = 0;   // -12..+12 dB
        uint8_t  eqMidQ         = 10;  // +0x2C raw MidReso (10..120 -> Q 1.0..12.0)
        uint8_t  eqHiFreq       = 46;  // +0x2D index (46 = 4.0 kHz)
        int8_t   eqHiGain       = 0;   // -12..+12 dB
        bool     enabled        = true;
    };

    MdspEffects();
    void reset();
    void clearAudioState();

    // H8/3002 Bus interface (0x400000..0x40003F)
    void    write8(uint32_t offset, uint8_t val);
    uint8_t read8(uint32_t offset) const;

    void setParams(const Params& p);
    const Params& getParams() const { return params_; }

    // Process one stereo sample at 48 kHz
    void processSample(float dryL, float dryR, float& outL, float& outR);

    uint64_t getWriteCount() const { return writeCount_; }

private:
    // Hardware MDSP register shadows
    uint8_t addrLatch_ = 0;
    std::array<uint8_t, 64>  regs_{};
    std::array<uint8_t, 24>  mixTable_{};
    std::array<uint8_t, 128> coefTable_{};
    uint64_t writeCount_ = 0;

    Params params_{};

    // Variation FX state (Chorus/Flanger/Symphonic/Phaser/AutoPan/Rotary/Pitch/Exciter/Comp/Wah/Dist/OD/AmpSim)
    std::vector<float> modBufL_, modBufR_;
    int   modWriteIdx_ = 0;
    float lfoPhase_    = 0.0f;
    float rotHornPhase_ = 0.0f;
    float rotDrumPhase_ = 0.0f;
    float rotLpL_ = 0.0f, rotLpR_ = 0.0f;
    float pitchPhase_  = 0.0f;
    float modFbL_ = 0.0f, modFbR_ = 0.0f;
    float phaserAp_[4][2] = {};
    float phaserFbL_ = 0.0f, phaserFbR_ = 0.0f;
    float excHpL_ = 0.0f, excHpR_ = 0.0f;
    float compEnv_ = 0.0f;
    float wahEnv_ = 0.0f;
    float wahLp_[2] = {}, wahBp_[2] = {};
    float drvLp_[2][2] = {};

    // Cached variation effect coefficients (recomputed only when params change)
    uint16_t cachedPitchP1_ = 0xFFFFu;
    uint16_t cachedPitchP2_ = 0xFFFFu;
    float    cachedPitchRatio_ = 1.0f;
    uint16_t cachedCompP1_ = 0xFFFFu;
    uint16_t cachedCompP2_ = 0xFFFFu;
    float    cachedCompAttC_ = 0.99f;
    float    cachedCompRelC_ = 0.999f;

    // Stereo Delay state (up to ~1.48s @ 44.1 kHz)
    std::vector<float> dlyBufL_, dlyBufR_;
    int   dlyWriteIdx_ = 0;
    int   dlyDirtyCount_ = 0;
    float dlyLpL_ = 0.0f, dlyLpR_ = 0.0f;

    // 8-comb + 4-allpass Freeverb-style Stereo Reverb
    static constexpr int kNumCombs = 4;
    static constexpr int kNumAllp  = 2;
    std::vector<float> combL_[kNumCombs], combR_[kNumCombs];
    int   combLenL_[kNumCombs] = {}, combLenR_[kNumCombs] = {};
    int   combIdxL_[kNumCombs] = {}, combIdxR_[kNumCombs] = {};
    float combLpL_[kNumCombs]  = {}, combLpR_[kNumCombs]  = {};
    std::vector<float> allpL_[kNumAllp], allpR_[kNumAllp];
    int   allpLenL_[kNumAllp]  = {}, allpLenR_[kNumAllp]  = {};
    int   allpIdxL_[kNumAllp]  = {}, allpIdxR_[kNumAllp]  = {};

    // 3-band parametric EQ biquads (low shelf, peaking mid, high shelf)
    struct Biquad {
        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
        float z1[2] = {}, z2[2] = {};
        void resetState() { z1[0] = z1[1] = z2[0] = z2[1] = 0.0f; }
        float process(int ch, float x);
    };
    Biquad eqLow_{};
    Biquad eqMid_{};
    Biquad eqHi_{};

    void updateReverbLengths();
    void updateEqCoeffs();
    static float readInterp(const std::vector<float>& buf, int writeIdx, float delaySamples);
};

} // namespace openan1x
