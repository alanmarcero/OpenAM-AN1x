/* SPDX-License-Identifier: MPL-2.0 */
#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace openan1x {

// Yamaha YSS233-F ("MDSP") Effects DSP @ 0x400000..0x400031.
// Emulates the hardware bus register interface for the AN1x H8/3002 firmware and renders
// the AN1x stereo effects chain (Variation Effect, Stereo Delay, Reverb, and 3-Band EQ)
// at the native 48 kHz internal clock.
class MdspEffects {
public:
    static constexpr double kSampleRate = 44100.0;

    // Live high-level effect parameters read from AN1x active voice common memory
    struct Params {
        uint8_t variType  = 0;  // 0=Thru, 1=Chorus1, 2=Chorus2, 3=Flanger, 4=Symphonic, 5=Phaser, 6=AutoPan, 7=Rotary, 8=Pitch, 9=Exciter, 10=Comp, 11=Wah, 12=Dist, 13=Overdrive, 14=AmpSim
        uint8_t variWet   = 0;  // 0..127 (Dry/Wet)
        uint8_t variP1    = 40; // Speed / Drive / Rate
        uint8_t variP2    = 40; // Depth / Feedback
        uint8_t delayType = 0;  // 0=LCR, 1=L/R, 2=Echo, 3=Cross, 4=Tempo
        uint8_t delayTime = 40; // 0..127
        uint8_t delayFb   = 40; // 0..127 (64 = 0%)
        uint8_t delayLvl  = 0;  // 0..127
        uint8_t revType   = 0;  // 0=Hall1, 1=Hall2, 2=Room1..3, 5=Stage1..2, 7=Plate
        uint8_t revTime   = 40; // 0..127
        uint8_t revLvl    = 0;  // 0..127
        int8_t  eqLowGain = 0;  // -12..+12 dB
        int8_t  eqMidGain = 0;  // -12..+12 dB
        int8_t  eqHiGain  = 0;  // -12..+12 dB
        bool    enabled   = true;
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

    // Variation FX state (Chorus/Flanger/Symphonic/Phaser/AutoPan/Overdrive)
    std::vector<float> modBufL_, modBufR_;
    int   modWriteIdx_ = 0;
    float lfoPhase_    = 0.0f;
    float phaserAp_[4][2] = {};

    // Stereo Delay state (up to 1.5s @ 48 kHz)
    std::vector<float> dlyBufL_, dlyBufR_;
    int   dlyWriteIdx_ = 0;
    float dlyLpL_ = 0.0f, dlyLpR_ = 0.0f;

    // 8-comb + 4-allpass Freeverb-style Stereo Reverb
    static constexpr int kNumCombs = 4;
    static constexpr int kNumAllp  = 2;
    std::vector<float> combL_[kNumCombs], combR_[kNumCombs];
    int   combIdxL_[kNumCombs] = {}, combIdxR_[kNumCombs] = {};
    float combLpL_[kNumCombs]  = {}, combLpR_[kNumCombs]  = {};
    std::vector<float> allpL_[kNumAllp], allpR_[kNumAllp];
    int   allpIdxL_[kNumAllp]  = {}, allpIdxR_[kNumAllp]  = {};

    // 3-band EQ biquad state
    float eqLowState_[2][2] = {};
    float eqHiState_[2][2]  = {};
    float lowGainLin_ = 1.0f;
    float midGainLin_ = 1.0f;
    float hiGainLin_  = 1.0f;

    static float readInterp(const std::vector<float>& buf, int writeIdx, float delaySamples);
};

} // namespace openan1x
