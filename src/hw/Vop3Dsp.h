/*
 * Derived from musicastudio/VOP3 (BSD-3-Clause)
 * Copyright (c) Wouter van Nifterick, Zhiyuan Wan, and James Hansen.
 * Adapted for OpenAN1x (AN1x Dual-VOP3 Hardware Emulator).
 */
#pragma once
#include <cstddef>

#include "Yss236Core.h"
#include <cstdint>

namespace openan1x {

namespace vop3reg {
enum Reg : uint32_t {
    SELECT        = 0x00,
    UPLOAD_CTRL   = 0x01,
    CHIP_CFG      = 0x05,
    PROGRAM       = 0x0A, // w0..w4 at 0x0A down to 0x06
    COEF          = 0x0B,
    TAG           = 0x0C,
    SLOT_HIGH     = 0x0D,
    SLOT_LOW      = 0x0E,
    RAM_ADDR_HI   = 0x0F,
    RAM_ADDR_LO   = 0x10,
    RAM_DATA      = 0x11,
    RAM_DATA_ZERO = 0x12,
    TRIGGER       = 0x14,
    CONFIG        = 0x16,
    UPLOADING     = 0x17,
    AN_CFG        = 0x1B,
    LFO_CLEAR     = 0x1C,
    LFO_RESET     = 0x20,
    EG_STATUS     = 0x21,
    EG_LEVEL      = 0x22, // Read by AN1x/PLG150-AN EG driver: current EG level << 6
    LFO_SPEED     = 0x24,
    LFO_WAVE      = 0x25,
    LFO_DEPTH     = 0x26,
    LFO_DIRECTION = 0x27,
    LFO_REG28     = 0x28,
    LFO_SLEW      = 0x29,
    LFO_MODE      = 0x2A,
    EG_RATE       = 0x2B,
    EG_TARGET     = 0x2C,
    EG_AIM        = 0x2D,
};
constexpr uint32_t AUTO_INCREMENT = 0x8000;
enum Wave { TRIANGLE, SAW_DOWN, SAW_UP, SQUARE, SINE, SAMPLE_HOLD };
} // namespace vop3reg

// Full YSS236-F ("VOP3") chip wrapper: host register interface, 16 LFOs, 16 EGs,
// AN1x 1 Mbit table Mask ROM loader, and 48 kHz sample execution.
class Vop3Dsp {
public:
    static constexpr double WORD = 8.0;
    static constexpr int    SR   = 44100;
    static constexpr double FEG_SEG_S    = 1.33e-4;
    static constexpr double FEG_RATE_OCT = 15.5;
    static constexpr double FEG_FLAT_S   = 0.78;

    Yss236Core core;

    struct Eg {
        double  level  = 0.0;
        double  k      = 0.0;
        int16_t target = 0;
        int16_t aim    = 0;
        uint8_t rate   = 255;
        int8_t  side   = 0;
        int32_t flat   = 0;
    };

    Vop3Dsp();
    void reset(bool keepMaskRom = true);

    // Reconstruct the AN1x 1 Mbit VOP3 Table Mask ROM directly from the big-endian AN1x v1.04
    // CPU ROM table copy at 0x0E496C (word-for-word identical over 0x0000..0x5020 + scaled clippers).
    static std::shared_ptr<const Yss236Core::MaskRomTable> buildAn1xMaskRom(const uint8_t* cpuRom, size_t cpuRomSize);
    void setMaskRom(std::shared_ptr<const Yss236Core::MaskRomTable> rom);
    bool loadAn1xMaskRomFromCpuRom(const uint8_t* cpuRom, size_t cpuRomSize);

    // Host 16-bit register interface (reg = (busAddr & 0xFF) >> 1)
    void     writeReg(uint32_t reg, uint16_t val);
    uint16_t readReg(uint32_t reg) const;

    // IRQ line output to H8/3002 IRQ4
    bool isIrqPending() const { return (done_ & enable_) != 0; }

    // Advance one 44.1 kHz sample (EGs + LFOs + 512-step microcode pass)
    void runSample();
    static void runDualSample(Vop3Dsp& v0, Vop3Dsp& v1);

    // Accessors for diagnostics & UI metering
    const Eg& getEg(int i) const { return eg_[i & 15]; }
    uint16_t  getLfoReg(int n, int r) const { return lfoReg_[n & 15][r & 3]; }
    uint16_t  getDoneMask() const { return done_; }
    uint16_t  getEnableMask() const { return enable_; }
    uint64_t  getWriteCount() const { return writeCount_; }
    bool      isRunning() const { return running_; }

private:
    uint16_t select_ = 0;
    uint16_t lfoReg_[Yss236Core::LFOS][7] = {}; // regs 0x24..0x2A
    double   lfoDc_[Yss236Core::LFOS]     = {}; // smoothed DC/pitch target (in register units)
    double   lfoSlewK_[Yss236Core::LFOS]  = {}; // cached 1.0 / (1.0 + slew * 0.5)
    uint32_t phase_[Yss236Core::LFOS]     = {};
    uint32_t rnd_ = 1;
    float    hold_[Yss236Core::LFOS]      = {};
    Eg       eg_[16]                      = {};
    uint16_t done_   = 0;
    uint16_t enable_ = 0;
    uint16_t config_[16] = {};
    uint16_t uploading_  = 0;
    bool     running_    = false;
    uint64_t writeCount_ = 0;

    void  prepareSampleInputs();
    void  egWrite(int n, uint32_t reg, uint16_t val);
    float evalLfo(int n) const;
};

} // namespace openan1x
