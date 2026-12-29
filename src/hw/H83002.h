/* SPDX-License-Identifier: MPL-2.0 */
#pragma once

#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>

#if defined(_MSC_VER) && !defined(__clang__)
#define OPENAN1X_BSWAP16(x) _byteswap_ushort(x)
#define OPENAN1X_BSWAP32(x) _byteswap_ulong(x)
#endif
#if !defined(_MSC_VER) || defined(__clang__)
#define OPENAN1X_BSWAP16(x) __builtin_bswap16(x)
#define OPENAN1X_BSWAP32(x) __builtin_bswap32(x)
#endif

namespace openan1x {

// Bus interface connecting the Hitachi HD6413002 (H8/3002) CPU to external memory & I/O.
class H8Bus {
public:
    virtual ~H8Bus() = default;
    virtual uint8_t  read8(uint32_t addr) = 0;
    virtual void     write8(uint32_t addr, uint8_t val) = 0;
    virtual uint16_t read16(uint32_t addr) {
        uint16_t hi = read8(addr);
        uint16_t lo = read8((addr + 1) & 0x00FFFFFFu);
        return uint16_t((hi << 8) | lo);
    }
    virtual void write16(uint32_t addr, uint16_t val) {
        write8(addr, uint8_t(val >> 8));
        write8((addr + 1) & 0x00FFFFFFu, uint8_t(val & 0xFF));
    }

    // Port I/O hooks (called whenever firmware reads/writes H8/3002 GPIO ports 0xFFC8..0xFFD6)
    virtual uint8_t onPortRead(uint8_t sfrOffset, uint8_t latchedOut, uint8_t ddr) {
        (void)sfrOffset; (void)ddr;
        return latchedOut;
    }
    virtual void onPortWrite(uint8_t sfrOffset, uint8_t val, uint8_t prevVal) {
        (void)sfrOffset; (void)val; (void)prevVal;
    }

    // 10-bit A/D Converter input callback (channel 0..7, returns 0..1023)
    virtual uint16_t onAdcSample(int channel) {
        (void)channel;
        return 512;
    }

    // SCI1 (MIDI) transmit byte callback
    virtual void onSci1TxByte(uint8_t byte) { (void)byte; }

    // External IRQ4 line state (active-low or level check — returns true when VOP3 IRQ is pending)
    virtual bool isIrq4Asserted() const { return false; }
};

// Cycle-accurate Hitachi HD6413002 (H8/300H architecture, 16 MHz) CPU & on-chip peripherals.
class H83002 {
public:
    static constexpr double kClockHz = 16000000.0;

    // CCR flag bits
    static constexpr uint8_t kFlagI  = 0x80;
    static constexpr uint8_t kFlagUI = 0x40;
    static constexpr uint8_t kFlagH  = 0x20;
    static constexpr uint8_t kFlagU  = 0x10;
    static constexpr uint8_t kFlagN  = 0x08;
    static constexpr uint8_t kFlagZ  = 0x04;
    static constexpr uint8_t kFlagV  = 0x02;
    static constexpr uint8_t kFlagC  = 0x01;

    // Exception/Interrupt Vector Numbers (H8/3002 Advanced Mode)
    static constexpr int kVecReset = 0;
    static constexpr int kVecNmi   = 7;
    static constexpr int kVecIrq0  = 12;
    static constexpr int kVecIrq4  = 16;
    static constexpr int kVecImia0 = 24;
    static constexpr int kVecImib0 = 25;
    static constexpr int kVecOvi0  = 26;
    static constexpr int kVecImia1 = 28;
    static constexpr int kVecImib1 = 29;
    static constexpr int kVecOvi1  = 30;
    static constexpr int kVecImia2 = 32;
    static constexpr int kVecImib2 = 33;
    static constexpr int kVecOvi2  = 34;
    static constexpr int kVecImia3 = 36;
    static constexpr int kVecImib3 = 37;
    static constexpr int kVecOvi3  = 38;
    static constexpr int kVecImia4 = 40;
    static constexpr int kVecImib4 = 41;
    static constexpr int kVecOvi4  = 42;
    static constexpr int kVecEri0  = 52;
    static constexpr int kVecRxi0  = 53;
    static constexpr int kVecTxi0  = 54;
    static constexpr int kVecTei0  = 55;
    static constexpr int kVecEri1  = 56;
    static constexpr int kVecRxi1  = 57;
    static constexpr int kVecTxi1  = 58;
    static constexpr int kVecTei1  = 59;
    static constexpr int kVecAdi   = 60;

    explicit H83002(H8Bus& bus);

    void reset();
    void setFastMemory(const uint8_t* rom, uint32_t romSize,
                       uint8_t* ram, uint32_t ramBase, uint32_t ramSize,
                       uint32_t ramWatchLimit = 0) noexcept {
        fastRom_ = rom;
        fastRomSize_ = romSize;
        fastRam_ = ram;
        fastRamBase_ = ramBase;
        fastRamSize_ = ramSize;
        fastRamWatchLimit_ = ramWatchLimit;
    }
    uint64_t getFastRamWatchWriteCount() const noexcept { return fastRamLowWriteGen_; }
    int  step(); // Execute one instruction (or take interrupt), return cycles consumed
    int  runCycles(int cycles); // Execute at least `cycles` ticks; returns actual cycles executed
    bool batchPeripherals = true;

    // Feed an incoming MIDI byte into SCI1 RX FIFO
    void pushSci1RxByte(uint8_t byte);
    bool hasPendingSci1Rx() const noexcept { return sci1RxCount_ > 0; }

    // Diagnostics & state inspection
    uint32_t getPc() const { return pc_; }
    uint8_t  getCcr() const { return ccr_; }
    uint32_t getEr(int r) const { return er_[r & 7]; }
    uint64_t getTotalCycles() const { return totalCycles_; }
    uint64_t getUnknownOpCount() const { return unknownOpCount_; }
    uint32_t getLastUnknownPc() const { return lastUnknownPc_; }
    uint16_t getLastUnknownOp() const { return lastUnknownOp_; }
    bool     isSleeping() const { return sleeping_; }

    // Serialization for DAW state save/restore
    struct State {
        uint32_t er[8];
        uint32_t pc;
        uint8_t  ccr;
        uint8_t  sleeping;
        uint8_t  pad[2];
        uint64_t totalCycles;
        uint8_t  internalRam[512]; // 0xFFFD10..0xFFFF0F
        uint8_t  sfr[256];         // 0xFFFF00..0xFFFFFF (uses 0x60..0xFF)
        uint16_t ituTcnt[5];
        uint16_t ituGra[5];
        uint16_t ituGrb[5];
        uint16_t ituSub[5];
        uint8_t  sci1RxBuf[256];
        uint8_t  sci1RxHead;
        uint8_t  sci1RxTail;
        uint16_t sci1RxCount;
        int32_t  sci1RxDelay;
        int32_t  sci1TxDelay;
        int32_t  adcDelay;
        uint8_t  prevIrq4;
        uint8_t  pad2[3];
    };
    State captureState() const;
    void  restoreState(const State& s);

private:
    H8Bus& bus_;
    const uint8_t* fastRom_ = nullptr;
    uint32_t fastRomSize_ = 0;
    uint8_t* fastRam_ = nullptr;
    uint32_t fastRamBase_ = 0;
    uint32_t fastRamSize_ = 0;
    uint32_t fastRamWatchLimit_ = 0;
    uint64_t fastRamLowWriteGen_ = 0;

    uint32_t er_[8] = {};
    uint32_t pc_ = 0;
    uint8_t  ccr_ = kFlagI | kFlagUI;
    bool     sleeping_ = false;
    bool     inhibitIrq_ = false; // H8/300H inhibits interrupts for 1 instr after LDC/ANDC/ORC/XORC CCR
    uint64_t totalCycles_ = 0;
    uint64_t unknownOpCount_ = 0;
    uint32_t lastUnknownPc_ = 0;
    uint16_t lastUnknownOp_ = 0;

    // On-chip 512-byte RAM: 0xFFFD10..0xFFFF0F
    std::array<uint8_t, 512> internalRam_{};

    // On-chip SFR register shadow: 0xFFFF00..0xFFFFFF
    std::array<uint8_t, 256> sfr_{};

    // ITU 5-channel 16-bit timers (0..4)
    uint16_t ituTcnt_[5] = {};
    uint16_t ituGra_[5]  = {};
    uint16_t ituGrb_[5]  = {};
    uint16_t ituSub_[5]  = {};

    // SCI1 MIDI RX ring buffer & timing
    std::array<uint8_t, 256> sci1RxBuf_{};
    uint8_t  sci1RxHead_  = 0;
    uint8_t  sci1RxTail_  = 0;
    uint16_t sci1RxCount_ = 0;
    int32_t  sci1RxDelay_ = 0;
    int32_t  sci1TxDelay_ = 0;

    // A/D converter conversion timer
    int32_t  adcDelay_ = 0;
    int32_t  pendingPeriphCycles_ = 0;
    int32_t  nextPeriphEventCycles_ = 0;
    bool     prevIrq4_ = false;
    bool     irq4Cached_ = false;
    bool     useCachedIrq4_ = false;
    bool     irqMaybePending_ = true;

    inline bool readIrq4() const { return useCachedIrq4_ ? irq4Cached_ : bus_.isIrq4Asserted(); }
    inline void refreshIrq4() {
        if (useCachedIrq4_) {
            const bool now = bus_.isIrq4Asserted();
            if (now != irq4Cached_) {
                irq4Cached_ = now;
                irqMaybePending_ = true;
                if ((sfr_[0xF4] & 0x10u) != 0 && now != prevIrq4_)
                    nextPeriphEventCycles_ = 0;
            } else if (now) {
                irqMaybePending_ = true;
            }
        } else {
            irqMaybePending_ = true;
        }
    }

    // Memory access routing (handles internal RAM & SFRs vs external bus)
    uint8_t  memRead8(uint32_t addr);
    void     memWrite8(uint32_t addr, uint8_t val);
    uint16_t memRead16(uint32_t addr);
    void     memWrite16(uint32_t addr, uint16_t val);
    uint32_t memRead32(uint32_t addr);
    void     memWrite32(uint32_t addr, uint32_t val);

    uint8_t  sfrRead8(uint8_t off);
    void     sfrWrite8(uint8_t off, uint8_t val);
    uint16_t sfrRead16(uint8_t off);
    void     sfrWrite16(uint8_t off, uint16_t val);

    void     tickPeripherals(int cycles);
    void     flushPeripherals();
    void     updateNextPeriphEvent() noexcept;
    bool     checkInterrupts();
    void     takeInterrupt(int vec);
    bool     canAcceptPriority(int prio) const;

    // Register helpers
    uint8_t  getR8(int idx) const {
        int r = idx & 7;
        return (idx & 8) ? uint8_t(er_[r] & 0xFFu) : uint8_t((er_[r] >> 8) & 0xFFu);
    }
    void setR8(int idx, uint8_t v) {
        int r = idx & 7;
        if (idx & 8) er_[r] = (er_[r] & 0xFFFFFF00u) | uint32_t(v);
        else         er_[r] = (er_[r] & 0xFFFF00FFu) | (uint32_t(v) << 8);
    }
    uint16_t getR16(int idx) const {
        int r = idx & 7;
        return (idx & 8) ? uint16_t((er_[r] >> 16) & 0xFFFFu) : uint16_t(er_[r] & 0xFFFFu);
    }
    void setR16(int idx, uint16_t v) {
        int r = idx & 7;
        if (idx & 8) er_[r] = (er_[r] & 0x0000FFFFu) | (uint32_t(v) << 16);
        else         er_[r] = (er_[r] & 0xFFFF0000u) | uint32_t(v);
    }
    uint32_t getR32(int idx) const { return er_[idx & 7]; }
    void     setR32(int idx, uint32_t v) { er_[idx & 7] = v; }

    inline uint16_t fetch16() {
        const uint32_t a = pc_ & 0x00FFFFFEu;
        if (a + 1u < fastRomSize_) {
            pc_ = a + 2u;
            uint16_t raw = 0;
            std::memcpy(&raw, fastRom_ + a, sizeof(raw));
            return OPENAN1X_BSWAP16(raw);
        }
        pc_ = (pc_ + 2u) & 0x00FFFFFFu;
        return memRead16(a);
    }
    uint32_t fetch32() {
        const uint32_t a = pc_ & 0x00FFFFFEu;
        if (fastRomSize_ >= 4u && a <= fastRomSize_ - 4u) {
            pc_ = (pc_ + 4) & 0x00FFFFFFu;
            uint32_t raw = 0;
            std::memcpy(&raw, fastRom_ + a, sizeof(raw));
            return OPENAN1X_BSWAP32(raw);
        }
        const uint32_t v = memRead32(pc_);
        pc_ = (pc_ + 4) & 0x00FFFFFFu;
        return v;
    }

    void push16(uint16_t v) {
        er_[7] = (er_[7] - 2) & 0x00FFFFFFu;
        memWrite16(er_[7], v);
    }
    uint16_t pop16() {
        uint16_t v = memRead16(er_[7]);
        er_[7] = (er_[7] + 2) & 0x00FFFFFFu;
        return v;
    }
    void push32(uint32_t v) {
        er_[7] = (er_[7] - 4) & 0x00FFFFFFu;
        memWrite32(er_[7], v);
    }
    uint32_t pop32() {
        uint32_t v = memRead32(er_[7]);
        er_[7] = (er_[7] + 4) & 0x00FFFFFFu;
        return v;
    }

    // Flag & ALU helpers
    void setNZV8(uint8_t v) {
        ccr_ = uint8_t((ccr_ & ~(kFlagN | kFlagZ | kFlagV)) | ((v & 0x80u) ? kFlagN : 0) | (v == 0 ? kFlagZ : 0));
    }
    void setNZV16(uint16_t v) {
        ccr_ = uint8_t((ccr_ & ~(kFlagN | kFlagZ | kFlagV)) | ((v & 0x8000u) ? kFlagN : 0) | (v == 0 ? kFlagZ : 0));
    }
    void setNZV32(uint32_t v) {
        ccr_ = uint8_t((ccr_ & ~(kFlagN | kFlagZ | kFlagV)) | ((v & 0x80000000u) ? kFlagN : 0) | (v == 0 ? kFlagZ : 0));
    }
    bool evalCond(int cc) const;
    uint8_t  aluAdd8(uint8_t dst, uint8_t src, bool withCarry);
    uint16_t aluAdd16(uint16_t dst, uint16_t src);
    uint32_t aluAdd32(uint32_t dst, uint32_t src);
    uint8_t  aluSub8(uint8_t dst, uint8_t src, bool withBorrow);
    uint16_t aluSub16(uint16_t dst, uint16_t src);
    uint32_t aluSub32(uint32_t dst, uint32_t src);

    void execBitMemOp(uint32_t addr, uint8_t b2, uint8_t b3);
    void runAdcConversion();
};

} // namespace openan1x
