/* SPDX-License-Identifier: MPL-2.0 */
#include "H83002.h"
#include <algorithm>
#include <cstring>

namespace openan1x {

namespace {
constexpr uint8_t kItuTcr[5]  = { 0x64, 0x6E, 0x78, 0x82, 0x92 };
constexpr uint8_t kItuTier[5] = { 0x66, 0x70, 0x7A, 0x84, 0x94 };
constexpr uint8_t kItuTsr[5]  = { 0x67, 0x71, 0x7B, 0x85, 0x95 };
constexpr int     kItuVecA[5] = { H83002::kVecImia0, H83002::kVecImia1, H83002::kVecImia2, H83002::kVecImia3, H83002::kVecImia4 };
constexpr int     kItuVecB[5] = { H83002::kVecImib0, H83002::kVecImib1, H83002::kVecImib2, H83002::kVecImib3, H83002::kVecImib4 };
constexpr int     kItuVecO[5] = { H83002::kVecOvi0,  H83002::kVecOvi1,  H83002::kVecOvi2,  H83002::kVecOvi3,  H83002::kVecOvi4  };
} // namespace

H83002::H83002(H8Bus& bus) : bus_(bus) {
    reset();
}

void H83002::reset() {
    for (auto& r : er_) r = 0;
    ccr_ = kFlagI | kFlagUI;
    sleeping_ = false;
    inhibitIrq_ = false;
    totalCycles_ = 0;
    unknownOpCount_ = 0;
    lastUnknownPc_ = 0;
    lastUnknownOp_ = 0;

    internalRam_.fill(0);
    sfr_.fill(0);

    // H8/3002 SFR power-on defaults
    sfr_[0x60] = 0xE0; // TSTR
    sfr_[0x61] = 0xE0; // TSNC
    sfr_[0x62] = 0x80; // TMDR
    sfr_[0x63] = 0xC0; // TFCR
    for (int ch = 0; ch < 5; ++ch) {
        sfr_[kItuTcr[ch]]  = 0x80;
        sfr_[kItuTier[ch]] = 0xF8;
        sfr_[kItuTsr[ch]]  = 0xF8;
        ituTcnt_[ch] = 0;
        ituGra_[ch]  = 0xFFFF;
        ituGrb_[ch]  = 0xFFFF;
        ituSub_[ch]  = 0;
    }
    sfr_[0x90] = 0xC0; // TOER
    sfr_[0x91] = 0xFF; // TOCR

    // SCI0 / SCI1 defaults (TDRE=1, TEND=1)
    sfr_[0xB1] = 0xFF; // BRR0
    sfr_[0xB3] = 0xFF; // TDR0
    sfr_[0xB4] = 0x84; // SSR0
    sfr_[0xB9] = 0xFF; // BRR1
    sfr_[0xBB] = 0xFF; // TDR1
    sfr_[0xBC] = 0x84; // SSR1

    // ADC / Bus / System defaults
    sfr_[0xE8] = 0x00; // ADCSR
    sfr_[0xE9] = 0x7F; // ADCR
    sfr_[0xEC] = 0xFF; // ABWCR
    sfr_[0xED] = 0xFF; // ASTCR
    sfr_[0xEE] = 0xF3; // WCR
    sfr_[0xEF] = 0xFF; // WCER
    sfr_[0xF2] = 0x09; // SYSCR (UE=1, RAME=1)
    sfr_[0xF3] = 0xFC; // DIVCR

    sci1RxHead_ = 0;
    sci1RxTail_ = 0;
    sci1RxCount_ = 0;
    sci1RxDelay_ = 0;
    sci1TxDelay_ = 0;
    adcDelay_ = 0;
    pendingPeriphCycles_ = 0;
    nextPeriphEventCycles_ = 0;
    prevIrq4_ = false;
    irqMaybePending_ = true;

    pc_ = memRead32(0x000000) & 0x00FFFFFFu;
    updateNextPeriphEvent();
}

H83002::State H83002::captureState() const {
    State s{};
    std::memcpy(s.er, er_, sizeof(er_));
    s.pc = pc_;
    s.ccr = ccr_;
    s.sleeping = sleeping_ ? 1 : 0;
    s.pad[0] = inhibitIrq_ ? 1 : 0;
    s.totalCycles = totalCycles_;
    std::memcpy(s.internalRam, internalRam_.data(), internalRam_.size());
    std::memcpy(s.sfr, sfr_.data(), sfr_.size());
    std::memcpy(s.ituTcnt, ituTcnt_, sizeof(ituTcnt_));
    std::memcpy(s.ituGra, ituGra_, sizeof(ituGra_));
    std::memcpy(s.ituGrb, ituGrb_, sizeof(ituGrb_));
    std::memcpy(s.ituSub, ituSub_, sizeof(ituSub_));
    std::memcpy(s.sci1RxBuf, sci1RxBuf_.data(), sci1RxBuf_.size());
    s.sci1RxHead = sci1RxHead_;
    s.sci1RxTail = sci1RxTail_;
    s.sci1RxCount = sci1RxCount_;
    s.sci1RxDelay = sci1RxDelay_;
    s.sci1TxDelay = sci1TxDelay_;
    s.adcDelay = adcDelay_;
    s.prevIrq4 = prevIrq4_ ? 1 : 0;
    return s;
}

void H83002::restoreState(const State& s) {
    std::memcpy(er_, s.er, sizeof(er_));
    pc_ = s.pc;
    ccr_ = s.ccr;
    sleeping_ = (s.sleeping != 0);
    inhibitIrq_ = (s.pad[0] != 0);
    useCachedIrq4_ = false;
    irq4Cached_ = false;
    totalCycles_ = s.totalCycles;
    std::memcpy(internalRam_.data(), s.internalRam, internalRam_.size());
    std::memcpy(sfr_.data(), s.sfr, sfr_.size());
    std::memcpy(ituTcnt_, s.ituTcnt, sizeof(ituTcnt_));
    std::memcpy(ituGra_, s.ituGra, sizeof(ituGra_));
    std::memcpy(ituGrb_, s.ituGrb, sizeof(ituGrb_));
    std::memcpy(ituSub_, s.ituSub, sizeof(ituSub_));
    std::memcpy(sci1RxBuf_.data(), s.sci1RxBuf, sci1RxBuf_.size());
    sci1RxHead_ = s.sci1RxHead;
    sci1RxTail_ = s.sci1RxTail;
    sci1RxCount_ = s.sci1RxCount;
    sci1RxDelay_ = s.sci1RxDelay;
    sci1TxDelay_ = s.sci1TxDelay;
    adcDelay_ = s.adcDelay;
    pendingPeriphCycles_ = 0;
    prevIrq4_ = (s.prevIrq4 != 0);
    irqMaybePending_ = true;
    updateNextPeriphEvent();
}

void H83002::pushSci1RxByte(uint8_t byte) {
    irqMaybePending_ = true;
    if (sci1RxDelay_ <= 0)
        nextPeriphEventCycles_ = 0;
    if (sci1RxCount_ < 256) {
        sci1RxBuf_[sci1RxTail_] = byte;
        sci1RxTail_ = uint8_t(sci1RxTail_ + 1);
        ++sci1RxCount_;
        return;
    }
    // HD6413002 SSR1.ORER (bit 5) latches receive overrun when SCR1.RE (bit 4) is enabled
    if ((sfr_[0xBA] & 0x10u) != 0) {
        sfr_[0xBC] |= 0x20u;
    }
}

// -----------------------------------------------------------------------------
// Memory & On-Chip SFR Routing
// -----------------------------------------------------------------------------

uint8_t H83002::memRead8(uint32_t addr) {
    addr &= 0x00FFFFFFu;
    if (addr < fastRomSize_) return fastRom_[addr];
    const uint32_t ramOff = addr - fastRamBase_;
    if (ramOff < fastRamSize_) return fastRam_[ramOff];
    if (addr >= 0xFFFD10u && addr <= 0xFFFF0Fu) {
        return internalRam_[addr - 0xFFFD10u];
    }
    if (addr >= 0xFFFF60u) {
        return sfrRead8(uint8_t(addr & 0xFFu));
    }
    const uint8_t v = bus_.read8(addr);
    refreshIrq4();
    return v;
}

void H83002::memWrite8(uint32_t addr, uint8_t val) {
    addr &= 0x00FFFFFFu;
    const uint32_t ramOff = addr - fastRamBase_;
    if (ramOff < fastRamSize_) {
        fastRam_[ramOff] = val;
        if (ramOff < fastRamWatchLimit_) ++fastRamLowWriteGen_;
        return;
    }
    if (addr >= 0xFFFD10u && addr <= 0xFFFF0Fu) {
        internalRam_[addr - 0xFFFD10u] = val;
        return;
    }
    if (addr >= 0xFFFF60u) {
        sfrWrite8(uint8_t(addr & 0xFFu), val);
        return;
    }
    bus_.write8(addr, val);
    refreshIrq4();
}

uint16_t H83002::memRead16(uint32_t addr) {
    addr &= 0x00FFFFFEu; // Word accesses aligned on H8/300H
    if (fastRomSize_ >= 2u && addr <= fastRomSize_ - 2u) {
        uint16_t raw = 0;
        std::memcpy(&raw, fastRom_ + addr, sizeof(raw));
        return OPENAN1X_BSWAP16(raw);
    }
    const uint32_t ramOff = addr - fastRamBase_;
    if (fastRamSize_ >= 2u && ramOff <= fastRamSize_ - 2u) {
        uint16_t raw = 0;
        std::memcpy(&raw, fastRam_ + ramOff, sizeof(raw));
        return OPENAN1X_BSWAP16(raw);
    }
    const uint32_t iramOff = addr - 0xFFFD10u;
    if (iramOff <= 512u - 2u) {
        uint16_t raw = 0;
        std::memcpy(&raw, internalRam_.data() + iramOff, sizeof(raw));
        return OPENAN1X_BSWAP16(raw);
    }
    if (addr >= 0xFFFF60u) {
        return sfrRead16(uint8_t(addr & 0xFFu));
    }
    const uint16_t v = bus_.read16(addr);
    refreshIrq4();
    return v;
}

void H83002::memWrite16(uint32_t addr, uint16_t val) {
    addr &= 0x00FFFFFEu;
    const uint32_t ramOff = addr - fastRamBase_;
    if (fastRamSize_ >= 2u && ramOff <= fastRamSize_ - 2u) {
        const uint16_t be = OPENAN1X_BSWAP16(val);
        std::memcpy(fastRam_ + ramOff, &be, sizeof(be));
        if (ramOff < fastRamWatchLimit_) ++fastRamLowWriteGen_;
        return;
    }
    const uint32_t iramOff = addr - 0xFFFD10u;
    if (iramOff <= 512u - 2u) {
        const uint16_t be = OPENAN1X_BSWAP16(val);
        std::memcpy(internalRam_.data() + iramOff, &be, sizeof(be));
        return;
    }
    if (addr >= 0xFFFF60u) {
        sfrWrite16(uint8_t(addr & 0xFFu), val);
        return;
    }
    bus_.write16(addr, val);
    refreshIrq4();
}

uint32_t H83002::memRead32(uint32_t addr) {
    const uint32_t a = addr & 0x00FFFFFEu;
    if (fastRomSize_ >= 4u && a <= fastRomSize_ - 4u) {
        uint32_t raw = 0;
        std::memcpy(&raw, fastRom_ + a, sizeof(raw));
        return OPENAN1X_BSWAP32(raw);
    }
    const uint32_t ramOff = a - fastRamBase_;
    if (fastRamSize_ >= 4u && ramOff <= fastRamSize_ - 4u) {
        uint32_t raw = 0;
        std::memcpy(&raw, fastRam_ + ramOff, sizeof(raw));
        return OPENAN1X_BSWAP32(raw);
    }
    const uint32_t iramOff = a - 0xFFFD10u;
    if (iramOff <= 512u - 4u) {
        uint32_t raw = 0;
        std::memcpy(&raw, internalRam_.data() + iramOff, sizeof(raw));
        return OPENAN1X_BSWAP32(raw);
    }
    const uint32_t hi = memRead16(addr);
    const uint32_t lo = memRead16((addr + 2) & 0x00FFFFFFu);
    return (hi << 16) | lo;
}

void H83002::memWrite32(uint32_t addr, uint32_t val) {
    const uint32_t a = addr & 0x00FFFFFEu;
    const uint32_t ramOff = a - fastRamBase_;
    if (fastRamSize_ >= 4u && ramOff <= fastRamSize_ - 4u) {
        const uint32_t be = OPENAN1X_BSWAP32(val);
        std::memcpy(fastRam_ + ramOff, &be, sizeof(be));
        if (ramOff < fastRamWatchLimit_) ++fastRamLowWriteGen_;
        return;
    }
    const uint32_t iramOff = a - 0xFFFD10u;
    if (iramOff <= 512u - 4u) {
        const uint32_t be = OPENAN1X_BSWAP32(val);
        std::memcpy(internalRam_.data() + iramOff, &be, sizeof(be));
        return;
    }
    memWrite16(addr, uint16_t(val >> 16));
    memWrite16((addr + 2) & 0x00FFFFFFu, uint16_t(val & 0xFFFFu));
}

uint8_t H83002::sfrRead8(uint8_t off) {
    if (pendingPeriphCycles_ > 0)
        flushPeripherals();
    // ITU 16-bit register byte reads
    switch (off) {
        case 0x68: return uint8_t(ituTcnt_[0] >> 8);
        case 0x69: return uint8_t(ituTcnt_[0] & 0xFF);
        case 0x6A: return uint8_t(ituGra_[0]  >> 8);
        case 0x6B: return uint8_t(ituGra_[0]  & 0xFF);
        case 0x6C: return uint8_t(ituGrb_[0]  >> 8);
        case 0x6D: return uint8_t(ituGrb_[0]  & 0xFF);

        case 0x72: return uint8_t(ituTcnt_[1] >> 8);
        case 0x73: return uint8_t(ituTcnt_[1] & 0xFF);
        case 0x74: return uint8_t(ituGra_[1]  >> 8);
        case 0x75: return uint8_t(ituGra_[1]  & 0xFF);
        case 0x76: return uint8_t(ituGrb_[1]  >> 8);
        case 0x77: return uint8_t(ituGrb_[1]  & 0xFF);

        case 0x7C: return uint8_t(ituTcnt_[2] >> 8);
        case 0x7D: return uint8_t(ituTcnt_[2] & 0xFF);
        case 0x7E: return uint8_t(ituGra_[2]  >> 8);
        case 0x7F: return uint8_t(ituGra_[2]  & 0xFF);
        case 0x80: return uint8_t(ituGrb_[2]  >> 8);
        case 0x81: return uint8_t(ituGrb_[2]  & 0xFF);

        case 0x86: return uint8_t(ituTcnt_[3] >> 8);
        case 0x87: return uint8_t(ituTcnt_[3] & 0xFF);
        case 0x88: return uint8_t(ituGra_[3]  >> 8);
        case 0x89: return uint8_t(ituGra_[3]  & 0xFF);
        case 0x8A: return uint8_t(ituGrb_[3]  >> 8);
        case 0x8B: return uint8_t(ituGrb_[3]  & 0xFF);

        case 0x96: return uint8_t(ituTcnt_[4] >> 8);
        case 0x97: return uint8_t(ituTcnt_[4] & 0xFF);
        case 0x98: return uint8_t(ituGra_[4]  >> 8);
        case 0x99: return uint8_t(ituGra_[4]  & 0xFF);
        case 0x9A: return uint8_t(ituGrb_[4]  >> 8);
        case 0x9B: return uint8_t(ituGrb_[4]  & 0xFF);

        // GPIO port reads routed through board
        case 0xC7: return bus_.onPortRead(0xC7, sfr_[0xC7], sfr_[0xC5]);
        case 0xCB: return bus_.onPortRead(0xCB, sfr_[0xCB], sfr_[0xC9]);
        case 0xCF: return bus_.onPortRead(0xCF, sfr_[0xCF], sfr_[0xCD]);
        case 0xD2: return bus_.onPortRead(0xD2, sfr_[0xD2], sfr_[0xD0]);
        case 0xD3: return bus_.onPortRead(0xD3, sfr_[0xD3], sfr_[0xD1]);
        case 0xD6: return bus_.onPortRead(0xD6, sfr_[0xD6], sfr_[0xD4]);

        // ISR (0xFFF6): reflect live IRQ4 line when level-triggered (ISCR bit 4 == 0)
        case 0xF6: {
            uint8_t v = sfr_[0xF6];
            if ((sfr_[0xF4] & 0x10u) == 0 && bus_.isIrq4Asserted()) {
                v |= 0x10u;
            }
            return v;
        }
        default:
            return sfr_[off];
    }
}

void H83002::sfrWrite8(uint8_t off, uint8_t val) {
    if (pendingPeriphCycles_ > 0)
        flushPeripherals();
    uint8_t prev = sfr_[off];
    switch (off) {
        // ITU 16-bit registers
        case 0x68: ituTcnt_[0] = uint16_t((uint16_t(val) << 8) | (ituTcnt_[0] & 0xFF)); break;
        case 0x69: ituTcnt_[0] = uint16_t((ituTcnt_[0] & 0xFF00) | val); break;
        case 0x6A: ituGra_[0]  = uint16_t((uint16_t(val) << 8) | (ituGra_[0]  & 0xFF)); break;
        case 0x6B: ituGra_[0]  = uint16_t((ituGra_[0]  & 0xFF00) | val); break;
        case 0x6C: ituGrb_[0]  = uint16_t((uint16_t(val) << 8) | (ituGrb_[0]  & 0xFF)); break;
        case 0x6D: ituGrb_[0]  = uint16_t((ituGrb_[0]  & 0xFF00) | val); break;

        case 0x72: ituTcnt_[1] = uint16_t((uint16_t(val) << 8) | (ituTcnt_[1] & 0xFF)); break;
        case 0x73: ituTcnt_[1] = uint16_t((ituTcnt_[1] & 0xFF00) | val); break;
        case 0x74: ituGra_[1]  = uint16_t((uint16_t(val) << 8) | (ituGra_[1]  & 0xFF)); break;
        case 0x75: ituGra_[1]  = uint16_t((ituGra_[1]  & 0xFF00) | val); break;
        case 0x76: ituGrb_[1]  = uint16_t((uint16_t(val) << 8) | (ituGrb_[1]  & 0xFF)); break;
        case 0x77: ituGrb_[1]  = uint16_t((ituGrb_[1]  & 0xFF00) | val); break;

        case 0x7C: ituTcnt_[2] = uint16_t((uint16_t(val) << 8) | (ituTcnt_[2] & 0xFF)); break;
        case 0x7D: ituTcnt_[2] = uint16_t((ituTcnt_[2] & 0xFF00) | val); break;
        case 0x7E: ituGra_[2]  = uint16_t((uint16_t(val) << 8) | (ituGra_[2]  & 0xFF)); break;
        case 0x7F: ituGra_[2]  = uint16_t((ituGra_[2]  & 0xFF00) | val); break;
        case 0x80: ituGrb_[2]  = uint16_t((uint16_t(val) << 8) | (ituGrb_[2]  & 0xFF)); break;
        case 0x81: ituGrb_[2]  = uint16_t((ituGrb_[2]  & 0xFF00) | val); break;

        case 0x86: ituTcnt_[3] = uint16_t((uint16_t(val) << 8) | (ituTcnt_[3] & 0xFF)); break;
        case 0x87: ituTcnt_[3] = uint16_t((ituTcnt_[3] & 0xFF00) | val); break;
        case 0x88: ituGra_[3]  = uint16_t((uint16_t(val) << 8) | (ituGra_[3]  & 0xFF)); break;
        case 0x89: ituGra_[3]  = uint16_t((ituGra_[3]  & 0xFF00) | val); break;
        case 0x8A: ituGrb_[3]  = uint16_t((uint16_t(val) << 8) | (ituGrb_[3]  & 0xFF)); break;
        case 0x8B: ituGrb_[3]  = uint16_t((ituGrb_[3]  & 0xFF00) | val); break;

        case 0x96: ituTcnt_[4] = uint16_t((uint16_t(val) << 8) | (ituTcnt_[4] & 0xFF)); break;
        case 0x97: ituTcnt_[4] = uint16_t((ituTcnt_[4] & 0xFF00) | val); break;
        case 0x98: ituGra_[4]  = uint16_t((uint16_t(val) << 8) | (ituGra_[4]  & 0xFF)); break;
        case 0x99: ituGra_[4]  = uint16_t((ituGra_[4]  & 0xFF00) | val); break;
        case 0x9A: ituGrb_[4]  = uint16_t((uint16_t(val) << 8) | (ituGrb_[4]  & 0xFF)); break;
        case 0x9B: ituGrb_[4]  = uint16_t((ituGrb_[4]  & 0xFF00) | val); break;

        // ITU TSR write-0-to-clear (bits 7..3 stay 1)
        case 0x67: case 0x71: case 0x7B: case 0x85: case 0x95:
            sfr_[off] = uint8_t((sfr_[off] & (val | 0xF8u)) | 0xF8u);
            break;

        // SCI0 SSR write-0-to-clear
        case 0xB4:
            sfr_[0xB4] = uint8_t((sfr_[0xB4] & (val | 0x07u)) | (sfr_[0xB4] & 0x04u));
            break;

        // SCI1 TDR write -> transmit MIDI byte
        case 0xBB:
            sfr_[0xBB] = val;
            if (sfr_[0xBA] & 0x20u) { // TE enabled
                bus_.onSci1TxByte(val);
            }
            break;

        // SCI1 SSR write-0-to-clear (clearing TDRE starts TX)
        case 0xBC: {
            bool clearingTdre = ((prev & 0x80u) != 0) && ((val & 0x80u) == 0);
            sfr_[0xBC] = uint8_t((prev & (val | 0x07u)) | (prev & 0x04u));
            if (clearingTdre) {
                sfr_[0xBC] &= ~0x84u; // clear TDRE and TEND while shifting out
                sci1TxDelay_ = 5120; // ~320 us at 16 MHz (31,250 bps, 10 bits)
            }
            break;
        }

        // GPIO Ports
        case 0xC7: case 0xCB: case 0xCF: case 0xD2: case 0xD3: case 0xD6:
            sfr_[off] = val;
            bus_.onPortWrite(off, val, prev);
            refreshIrq4();
            break;

        // A/D Control/Status (0xFFE8)
        case 0xE8: {
            // Bit 7 (ADF) can only be cleared by writing 0
            uint8_t adf = (prev & 0x80u) & (val & 0x80u);
            sfr_[0xE8] = uint8_t(adf | (val & 0x7Fu));
            if (val & 0x20u) {
                // Perform conversion promptly so polling loops (0x001B00 / 0x001B62) never stall
                runAdcConversion();
            }
            break;
        }

        // ISR (0xFFF6): write-0-to-clear
        case 0xF6:
            sfr_[0xF6] = uint8_t(prev & val);
            break;

        default:
            sfr_[off] = val;
            break;
    }
    irqMaybePending_ = true;
    updateNextPeriphEvent();
}

uint16_t H83002::sfrRead16(uint8_t off) {
    if (pendingPeriphCycles_ > 0)
        flushPeripherals();
    switch (off) {
        case 0x68: return ituTcnt_[0];
        case 0x6A: return ituGra_[0];
        case 0x6C: return ituGrb_[0];
        case 0x72: return ituTcnt_[1];
        case 0x74: return ituGra_[1];
        case 0x76: return ituGrb_[1];
        case 0x7C: return ituTcnt_[2];
        case 0x7E: return ituGra_[2];
        case 0x80: return ituGrb_[2];
        case 0x86: return ituTcnt_[3];
        case 0x88: return ituGra_[3];
        case 0x8A: return ituGrb_[3];
        case 0x96: return ituTcnt_[4];
        case 0x98: return ituGra_[4];
        case 0x9A: return ituGrb_[4];
        default: {
            uint16_t hi = sfrRead8(off);
            uint16_t lo = sfrRead8(uint8_t(off + 1));
            return uint16_t((hi << 8) | lo);
        }
    }
}

void H83002::sfrWrite16(uint8_t off, uint16_t val) {
    if (pendingPeriphCycles_ > 0)
        flushPeripherals();
    switch (off) {
        case 0x68: ituTcnt_[0] = val; break;
        case 0x6A: ituGra_[0]  = val; break;
        case 0x6C: ituGrb_[0]  = val; break;
        case 0x72: ituTcnt_[1] = val; break;
        case 0x74: ituGra_[1]  = val; break;
        case 0x76: ituGrb_[1]  = val; break;
        case 0x7C: ituTcnt_[2] = val; break;
        case 0x7E: ituGra_[2]  = val; break;
        case 0x80: ituGrb_[2]  = val; break;
        case 0x86: ituTcnt_[3] = val; break;
        case 0x88: ituGra_[3]  = val; break;
        case 0x8A: ituGrb_[3]  = val; break;
        case 0x96: ituTcnt_[4] = val; break;
        case 0x98: ituGra_[4]  = val; break;
        case 0x9A: ituGrb_[4]  = val; break;
        default:
            sfrWrite8(off, uint8_t(val >> 8));
            sfrWrite8(uint8_t(off + 1), uint8_t(val & 0xFF));
            return;
    }
    irqMaybePending_ = true;
    updateNextPeriphEvent();
}

void H83002::runAdcConversion() {
    uint8_t adcsr = sfr_[0xE8];
    bool scan = (adcsr & 0x10u) != 0;
    int ch = adcsr & 0x07;
    if (!scan) {
        uint16_t sample = uint16_t(bus_.onAdcSample(ch) & 0x3FFu) << 6;
        int reg = (ch & 3) * 2;
        sfr_[0xE0 + reg]     = uint8_t(sample >> 8);
        sfr_[0xE0 + reg + 1] = uint8_t(sample & 0xFFu);
        sfr_[0xE8] = uint8_t((adcsr & ~0x20u) | 0x80u); // ADF=1, ADST=0
    } else {
        int base = ch & 4;
        int end  = ch & 3;
        for (int i = 0; i <= end; ++i) {
            uint16_t sample = uint16_t(bus_.onAdcSample(base + i) & 0x3FFu) << 6;
            int reg = i * 2;
            sfr_[0xE0 + reg]     = uint8_t(sample >> 8);
            sfr_[0xE0 + reg + 1] = uint8_t(sample & 0xFFu);
        }
        sfr_[0xE8] = uint8_t(adcsr | 0x80u); // ADF=1, keep ADST=1 in scan mode
    }
}

// -----------------------------------------------------------------------------
// Peripherals & Interrupt Controller
// -----------------------------------------------------------------------------

void H83002::tickPeripherals(int cycles) {
    // 1. ITU Channels 0..4
    uint8_t tstr = sfr_[0x60];
    for (int ch = 0; ch < 5; ++ch) {
        if ((tstr & (1u << ch)) == 0) continue;

        uint8_t tcr = sfr_[kItuTcr[ch]];
        int tpsc = tcr & 0x07;
        // Prescaler dividers: 0=/1, 1=/2, 2=/4, 3=/8; external TCLKA..D (4..7) = PKS shift clock (~31.25 kHz -> /512)
        static constexpr uint8_t kShift[8] = { 0, 1, 2, 3, 9, 9, 9, 9 };
        const uint8_t sh = kShift[tpsc];
        const int totalSub = int(ituSub_[ch]) + cycles;
        if (sh == 0) {
            ituSub_[ch] = 0;
        } else {
            const int div = 1 << sh;
            if (totalSub < div) {
                ituSub_[ch] = uint16_t(totalSub);
                continue;
            }
            ituSub_[ch] = uint16_t(totalSub & (div - 1));
        }
        const int ticks = totalSub >> sh;
        if (ticks <= 0) continue;

        uint8_t cclr = (tcr >> 5) & 0x03;
        uint32_t cur = ituTcnt_[ch];
        uint32_t gra = ituGra_[ch];
        uint32_t grb = ituGrb_[ch];

        // Compute distance to GRA, GRB, and 0x10000 wrap
        uint32_t next = cur + uint32_t(ticks);

        auto distTo = [&](uint32_t target) -> uint32_t {
            uint32_t dist = (target - cur) & 0xFFFFu;
            return (dist == 0) ? 0x10000u : dist;
        };

        const uint32_t uTicks = uint32_t(ticks);
        const uint32_t dA = distTo(gra);
        const uint32_t dB = distTo(grb);
        bool hitA = (dA <= uTicks);
        bool hitB = (dB <= uTicks);
        bool hitO = (next >= 0x10000u);

        // If the counter clears on compare match within this multi-cycle window, re-evaluate the other
        // compare register and overflow against the truncated pre-clear and post-clear spans.
        if (hitA && cclr == 1) {
            const uint32_t rem = uTicks - dA;
            next = rem % (gra + 1u);
            hitB = (dB <= dA) || (rem > 0u && grb <= gra && (rem > gra || grb <= rem));
            hitO = (cur + dA >= 0x10000u);
        } else if (hitB && cclr == 2) {
            const uint32_t rem = uTicks - dB;
            next = rem % (grb + 1u);
            hitA = (dA <= dB) || (rem > 0u && gra <= grb && (rem > grb || gra <= rem));
            hitO = (cur + dB >= 0x10000u);
        }

        if (hitA || hitB || hitO) {
            if (hitA) sfr_[kItuTsr[ch]] |= 0x01u;
            if (hitB) sfr_[kItuTsr[ch]] |= 0x02u;
            if (hitO) sfr_[kItuTsr[ch]] |= 0x04u;
            irqMaybePending_ = true;
        }
        ituTcnt_[ch] = uint16_t(next & 0xFFFFu);
    }

    // 2. SCI1 (MIDI UART @ 31,250 bps -> 1 byte per 5,120 CPU cycles @ 16 MHz)
    if (sci1TxDelay_ > 0) {
        sci1TxDelay_ -= cycles;
        if (sci1TxDelay_ <= 0) {
            sci1TxDelay_ = 0;
            sfr_[0xBC] |= 0x84u; // TDRE=1, TEND=1
            irqMaybePending_ = true;
        }
    }
    if (sci1RxDelay_ > 0) {
        sci1RxDelay_ -= cycles;
    }
    if (sci1RxDelay_ <= 0 && sci1RxCount_ > 0 && (sfr_[0xBA] & 0x10u) != 0) { // RE=1
        if ((sfr_[0xBC] & 0x40u) == 0) { // RDRF clear -> deliver next byte
            sfr_[0xBD] = sci1RxBuf_[sci1RxHead_];
            sci1RxHead_ = uint8_t(sci1RxHead_ + 1);
            --sci1RxCount_;
            sfr_[0xBC] |= 0x40u; // RDRF=1
            sci1RxDelay_ = 5120; // ~320 us MIDI byte spacing
            irqMaybePending_ = true;
        }
    }

    // 3. External IRQ4 edge detection (if ISCR bit 4 == 1)
    bool irq4Now = readIrq4();
    if ((sfr_[0xF4] & 0x10u) != 0) {
        if (irq4Now && !prevIrq4_) {
            sfr_[0xF6] |= 0x10u;
            irqMaybePending_ = true;
        }
    }
    prevIrq4_ = irq4Now;
}

void H83002::updateNextPeriphEvent() noexcept {
    int64_t nextCyc = 1 << 24;
    if (sci1RxCount_ > 0 && (sfr_[0xBA] & 0x10u) != 0 && (sfr_[0xBC] & 0x40u) == 0 && sci1RxDelay_ <= 0) {
        nextPeriphEventCycles_ = 0;
        return;
    }
    if (sci1TxDelay_ > 0)
        nextCyc = std::min<int64_t>(nextCyc, sci1TxDelay_);
    if (sci1RxDelay_ > 0)
        nextCyc = std::min<int64_t>(nextCyc, sci1RxDelay_);
    if (adcDelay_ > 0)
        nextCyc = std::min<int64_t>(nextCyc, adcDelay_);

    const uint8_t tstr = sfr_[0x60] & 0x1Fu;
    if (tstr != 0u) {
        static constexpr uint8_t kShift[8] = { 0, 1, 2, 3, 9, 9, 9, 9 };
        for (int ch = 0; ch < 5; ++ch) {
            if ((tstr & (1u << ch)) == 0u) continue;
            const uint8_t sh = kShift[sfr_[kItuTcr[ch]] & 0x07u];
            const uint32_t cur = ituTcnt_[ch];
            uint32_t dA = (uint32_t(ituGra_[ch]) - cur) & 0xFFFFu;
            if (dA == 0u) dA = 0x10000u;
            uint32_t dB = (uint32_t(ituGrb_[ch]) - cur) & 0xFFFFu;
            if (dB == 0u) dB = 0x10000u;
            const uint32_t dO = 0x10000u - cur;
            const uint32_t minTicks = std::min(dA, std::min(dB, dO));
            const int64_t eventCyc = (int64_t(minTicks) << sh) - int64_t(ituSub_[ch]);
            nextCyc = std::min<int64_t>(nextCyc, eventCyc);
        }
    }
    nextPeriphEventCycles_ = int(std::clamp<int64_t>(nextCyc, 0, 1 << 24));
}

void H83002::flushPeripherals() {
    if (pendingPeriphCycles_ > 0) {
        const int cyc = pendingPeriphCycles_;
        pendingPeriphCycles_ = 0;
        tickPeripherals(cyc);
    }
    updateNextPeriphEvent();
}

bool H83002::canAcceptPriority(int prio) const {
    bool ue = (sfr_[0xF2] & 0x08u) != 0;
    if (ue) {
        return (ccr_ & kFlagI) == 0;
    }
    // UE=0 (2-level interrupt mask mode used by HI-H8/300H RTOS on AN1x):
    // I=0 -> accept prio 0 & 1; I=1, UI=0 -> accept prio 1 only; I=1, UI=1 -> mask all
    if ((ccr_ & kFlagI) == 0) return true;
    if ((ccr_ & kFlagUI) == 0 && prio >= 1) return true;
    return false;
}

void H83002::takeInterrupt(int vec) {
    sleeping_ = false;
    uint32_t frame = (uint32_t(ccr_) << 24) | (pc_ & 0x00FFFFFFu);
    push32(frame);
    bool ue = (sfr_[0xF2] & 0x08u) != 0;
    if (ue) {
        ccr_ |= kFlagI;
    } else {
        ccr_ |= (kFlagI | kFlagUI);
    }
    pc_ = memRead32(uint32_t(vec) * 4u) & 0x00FFFFFFu;
}

bool H83002::checkInterrupts() {
    if (!canAcceptPriority(1)) { irqMaybePending_ = false; return false; }
    const uint8_t ituPend = ((sfr_[0x66] & sfr_[0x67]) | (sfr_[0x70] & sfr_[0x71]) |
                             (sfr_[0x7A] & sfr_[0x7B]) | (sfr_[0x84] & sfr_[0x85]) |
                             (sfr_[0x94] & sfr_[0x95])) & 0x07u;
    const uint8_t scr1q = sfr_[0xBA], ssr1q = sfr_[0xBC];
    const bool sciPend = ((scr1q & 0x40u) && (ssr1q & 0x78u)) || (((scr1q & ssr1q) & 0x84u) != 0);
    const bool adiPend = (sfr_[0xE8] & 0xC0u) == 0xC0u;
    if (!ituPend && !sciPend && !adiPend) {
        if ((sfr_[0xF5] & 0x10u) == 0) { irqMaybePending_ = false; return false; }
        const bool i4p = ((sfr_[0xF4] & 0x10u) == 0) ? readIrq4() : ((sfr_[0xF6] & 0x10u) != 0);
        if (!i4p) { irqMaybePending_ = false; return false; }
    }

    uint8_t ipra = sfr_[0xF8];
    uint8_t iprb = sfr_[0xF9];

    // Scan Priority 1 first, then Priority 0 (matches H8/3002 hardware priority arbitration)
    for (int pass = 1; pass >= 0; --pass) {
        if (!canAcceptPriority(pass)) continue;

        // IRQ4 (IPRA bit 4)
        int pIrq4 = (ipra & 0x10u) ? 1 : 0;
        if (pIrq4 == pass && (sfr_[0xF5] & 0x10u)) {
            bool pending = ((sfr_[0xF4] & 0x10u) == 0) ? readIrq4() : ((sfr_[0xF6] & 0x10u) != 0);
            if (pending) {
                if ((sfr_[0xF4] & 0x10u) != 0) sfr_[0xF6] &= ~0x10u;
                takeInterrupt(kVecIrq4);
                return true;
            }
        }

        // ITU0..ITU4 (IPRA bits 2,1,0; IPRB bits 7,6)
        const int ituPrio[5] = {
            (ipra & 0x04u) ? 1 : 0,
            (ipra & 0x02u) ? 1 : 0,
            (ipra & 0x01u) ? 1 : 0,
            (iprb & 0x80u) ? 1 : 0,
            (iprb & 0x40u) ? 1 : 0
        };
        for (int ch = 0; ch < 5; ++ch) {
            if (ituPrio[ch] != pass) continue;
            uint8_t en = sfr_[kItuTier[ch]] & 0x07u;
            uint8_t st = sfr_[kItuTsr[ch]]  & 0x07u;
            uint8_t m  = en & st;
            if (!m) continue;
            if (m & 0x01u) { takeInterrupt(kItuVecA[ch]); return true; }
            if (m & 0x02u) { takeInterrupt(kItuVecB[ch]); return true; }
            if (m & 0x04u) { takeInterrupt(kItuVecO[ch]); return true; }
        }

        // SCI1 (IPRB bit 2)
        int pSci1 = (iprb & 0x04u) ? 1 : 0;
        if (pSci1 == pass) {
            uint8_t scr1 = sfr_[0xBA];
            uint8_t ssr1 = sfr_[0xBC];
            if ((scr1 & 0x40u) && (ssr1 & 0x38u)) { takeInterrupt(kVecEri1); return true; }
            if ((scr1 & 0x40u) && (ssr1 & 0x40u)) { takeInterrupt(kVecRxi1); return true; }
            if ((scr1 & 0x80u) && (ssr1 & 0x80u)) { takeInterrupt(kVecTxi1); return true; }
            if ((scr1 & 0x04u) && (ssr1 & 0x04u)) { takeInterrupt(kVecTei1); return true; }
        }

        // A/D Converter (IPRB bit 1)
        int pAdi = (iprb & 0x02u) ? 1 : 0;
        if (pAdi == pass && (sfr_[0xE8] & 0xC0u) == 0xC0u) {
            takeInterrupt(kVecAdi);
            return true;
        }
    }
    irqMaybePending_ = false;
    return false;
}

// -----------------------------------------------------------------------------
// ALU & Condition Code Helpers
// -----------------------------------------------------------------------------

bool H83002::evalCond(int cc) const {
    bool c = (ccr_ & kFlagC) != 0;
    bool v = (ccr_ & kFlagV) != 0;
    bool z = (ccr_ & kFlagZ) != 0;
    bool n = (ccr_ & kFlagN) != 0;
    switch (cc & 0x0F) {
        case 0x0: return true;                   // RA
        case 0x1: return false;                  // RN
        case 0x2: return !(c || z);              // HI
        case 0x3: return (c || z);               // LS
        case 0x4: return !c;                     // CC / HS
        case 0x5: return c;                      // CS / LO
        case 0x6: return !z;                     // NE
        case 0x7: return z;                      // EQ
        case 0x8: return !v;                     // VC
        case 0x9: return v;                      // VS
        case 0xA: return !n;                     // PL
        case 0xB: return n;                      // MI
        case 0xC: return (n == v);               // GE
        case 0xD: return (n != v);               // LT
        case 0xE: return (!z && (n == v));       // GT
        case 0xF: return (z || (n != v));        // LE
    }
    return false;
}

uint8_t H83002::aluAdd8(uint8_t dst, uint8_t src, bool withCarry) {
    uint16_t cin = (withCarry && (ccr_ & kFlagC)) ? 1u : 0u;
    uint16_t res = uint16_t(dst) + uint16_t(src) + cin;
    uint8_t r8 = uint8_t(res);
    bool h = ((dst & 0x0Fu) + (src & 0x0Fu) + cin) > 0x0Fu;
    bool v = ((~(dst ^ src)) & (dst ^ r8) & 0x80u) != 0;
    bool c = (res > 0xFFu);
    bool n = (r8 & 0x80u) != 0;
    bool z = withCarry ? ((ccr_ & kFlagZ) && (r8 == 0)) : (r8 == 0);
    ccr_ = uint8_t((ccr_ & 0xD0u) | (h ? kFlagH : 0) | (n ? kFlagN : 0) | (z ? kFlagZ : 0) | (v ? kFlagV : 0) | (c ? kFlagC : 0));
    return r8;
}

uint16_t H83002::aluAdd16(uint16_t dst, uint16_t src) {
    uint32_t res = uint32_t(dst) + uint32_t(src);
    uint16_t r16 = uint16_t(res);
    bool h = ((dst & 0x0FFFu) + (src & 0x0FFFu)) > 0x0FFFu;
    bool v = ((~(dst ^ src)) & (dst ^ r16) & 0x8000u) != 0;
    bool c = (res > 0xFFFFu);
    bool n = (r16 & 0x8000u) != 0;
    bool z = (r16 == 0);
    ccr_ = uint8_t((ccr_ & 0xD0u) | (h ? kFlagH : 0) | (n ? kFlagN : 0) | (z ? kFlagZ : 0) | (v ? kFlagV : 0) | (c ? kFlagC : 0));
    return r16;
}

uint32_t H83002::aluAdd32(uint32_t dst, uint32_t src) {
    uint64_t res = uint64_t(dst) + uint64_t(src);
    uint32_t r32 = uint32_t(res);
    bool h = ((dst & 0x0FFFFFFFu) + (src & 0x0FFFFFFFu)) > 0x0FFFFFFFu;
    bool v = ((~(dst ^ src)) & (dst ^ r32) & 0x80000000u) != 0;
    bool c = (res > 0xFFFFFFFFull);
    bool n = (r32 & 0x80000000u) != 0;
    bool z = (r32 == 0);
    ccr_ = uint8_t((ccr_ & 0xD0u) | (h ? kFlagH : 0) | (n ? kFlagN : 0) | (z ? kFlagZ : 0) | (v ? kFlagV : 0) | (c ? kFlagC : 0));
    return r32;
}

uint8_t H83002::aluSub8(uint8_t dst, uint8_t src, bool withBorrow) {
    uint16_t bin = (withBorrow && (ccr_ & kFlagC)) ? 1u : 0u;
    uint16_t res = uint16_t(dst) - uint16_t(src) - bin;
    uint8_t r8 = uint8_t(res);
    bool h = int(dst & 0x0Fu) - int(src & 0x0Fu) - int(bin) < 0;
    bool v = (((dst ^ src) & (dst ^ r8)) & 0x80u) != 0;
    bool c = (res > 0xFFu);
    bool n = (r8 & 0x80u) != 0;
    bool z = withBorrow ? ((ccr_ & kFlagZ) && (r8 == 0)) : (r8 == 0);
    ccr_ = uint8_t((ccr_ & 0xD0u) | (h ? kFlagH : 0) | (n ? kFlagN : 0) | (z ? kFlagZ : 0) | (v ? kFlagV : 0) | (c ? kFlagC : 0));
    return r8;
}

uint16_t H83002::aluSub16(uint16_t dst, uint16_t src) {
    uint32_t res = uint32_t(dst) - uint32_t(src);
    uint16_t r16 = uint16_t(res);
    bool h = int(dst & 0x0FFFu) - int(src & 0x0FFFu) < 0;
    bool v = (((dst ^ src) & (dst ^ r16)) & 0x8000u) != 0;
    bool c = (res > 0xFFFFu);
    bool n = (r16 & 0x8000u) != 0;
    bool z = (r16 == 0);
    ccr_ = uint8_t((ccr_ & 0xD0u) | (h ? kFlagH : 0) | (n ? kFlagN : 0) | (z ? kFlagZ : 0) | (v ? kFlagV : 0) | (c ? kFlagC : 0));
    return r16;
}

uint32_t H83002::aluSub32(uint32_t dst, uint32_t src) {
    uint64_t res = uint64_t(dst) - uint64_t(src);
    uint32_t r32 = uint32_t(res);
    bool h = int64_t(dst & 0x0FFFFFFFu) - int64_t(src & 0x0FFFFFFFu) < 0;
    bool v = (((dst ^ src) & (dst ^ r32)) & 0x80000000u) != 0;
    bool c = (res > 0xFFFFFFFFull);
    bool n = (r32 & 0x80000000u) != 0;
    bool z = (r32 == 0);
    ccr_ = uint8_t((ccr_ & 0xD0u) | (h ? kFlagH : 0) | (n ? kFlagN : 0) | (z ? kFlagZ : 0) | (v ? kFlagV : 0) | (c ? kFlagC : 0));
    return r32;
}

void H83002::execBitMemOp(uint32_t addr, uint8_t b2, uint8_t b3) {
    uint8_t val = memRead8(addr);
    int bit = 0;
    if (b2 < 0x64) {
        bit = getR8(b3 >> 4) & 7;
    } else {
        bit = (b3 >> 4) & 7;
    }
    bool inv = ((b3 & 0x80u) != 0);
    uint8_t mask = uint8_t(1u << bit);
    bool curBit = (val & mask) != 0;

    switch (b2) {
        case 0x60: case 0x70: // BSET
            memWrite8(addr, uint8_t(val | mask));
            break;
        case 0x61: case 0x71: // BNOT
            memWrite8(addr, uint8_t(val ^ mask));
            break;
        case 0x62: case 0x72: // BCLR
            memWrite8(addr, uint8_t(val & ~mask));
            break;
        case 0x63: case 0x73: // BTST
            if (curBit) ccr_ &= ~kFlagZ;
            else        ccr_ |= kFlagZ;
            break;
        case 0x67: // BST / BIST
        {
            bool c = (ccr_ & kFlagC) != 0;
            if (inv) c = !c;
            if (c) val |= mask; else val &= ~mask;
            memWrite8(addr, val);
            break;
        }
        case 0x74: // BOR / BIOR
        {
            bool b = inv ? !curBit : curBit;
            if (b) ccr_ |= kFlagC;
            break;
        }
        case 0x75: // BXOR / BIXOR
        {
            bool b = inv ? !curBit : curBit;
            if (b) ccr_ ^= kFlagC;
            break;
        }
        case 0x76: // BAND / BIAND
        {
            bool b = inv ? !curBit : curBit;
            if (!b) ccr_ &= ~kFlagC;
            break;
        }
        case 0x77: // BLD / BILD
        {
            bool b = inv ? !curBit : curBit;
            if (b) ccr_ |= kFlagC; else ccr_ &= ~kFlagC;
            break;
        }
        default:
            break;
    }
}

// -----------------------------------------------------------------------------
// Instruction Execution Loop
// -----------------------------------------------------------------------------

int H83002::runCycles(int cycles) {
    if (!batchPeripherals) {
        if (pendingPeriphCycles_ > 0)
            flushPeripherals();
        useCachedIrq4_ = false;
        int ran = 0;
        while (ran < cycles)
            ran += step();
        return ran;
    }
    const bool irq4Now = bus_.isIrq4Asserted();
    if (irq4Now || irq4Now != irq4Cached_ || irq4Now != prevIrq4_) {
        irqMaybePending_ = true;
        if ((sfr_[0xF4] & 0x10u) != 0 && irq4Now != prevIrq4_)
            nextPeriphEventCycles_ = 0;
    }
    irq4Cached_ = irq4Now;
    useCachedIrq4_ = true;
    int ran = 0;
    while (ran < cycles) {
        const int rem = cycles - ran;
        if (rem >= 8 && !inhibitIrq_ && irq4Cached_ == prevIrq4_) {
            int q = 0;
            if (sleeping_) {
                q = 8;
            } else if ((pc_ & 1u) == 0u && pc_ + 1u < fastRomSize_) {
                uint16_t raw = 0;
                std::memcpy(&raw, fastRom_ + pc_, sizeof(raw));
                if (OPENAN1X_BSWAP16(raw) == 0x40FEu)
                    q = 4;
            }
            if (q > 0) {
                if (pendingPeriphCycles_ > 0)
                    flushPeripherals();
                if (irqMaybePending_ && checkInterrupts()) {
                    totalCycles_ += 16u;
                    pendingPeriphCycles_ += 16;
                    if (pendingPeriphCycles_ >= nextPeriphEventCycles_)
                        flushPeripherals();
                    ran += 16;
                    continue;
                }
                const int64_t maxSafe = std::min<int64_t>(int64_t(rem) + q, int64_t(nextPeriphEventCycles_) - 1);
                const int maxIter = (rem + q - 1) / q;
                const int k = (maxSafe >= q) ? int(std::min<int64_t>(maxIter, maxSafe / q)) : 0;
                if (k > 1) {
                    const int adv = k * q;
                    totalCycles_ += uint64_t(adv);
                    tickPeripherals(adv);
                    updateNextPeriphEvent();
                    ran += adv;
                    continue;
                }
            }
        }
        ran += step();
    }
    if (pendingPeriphCycles_ > 0)
        flushPeripherals();
    useCachedIrq4_ = false;
    return ran;
}

int H83002::step() {
    if (!inhibitIrq_ && (irqMaybePending_ || !useCachedIrq4_) && checkInterrupts()) {
        constexpr int cyc = 16;
        totalCycles_ += uint64_t(cyc);
        pendingPeriphCycles_ += cyc;
        if (!useCachedIrq4_ || pendingPeriphCycles_ >= nextPeriphEventCycles_)
            flushPeripherals();
        return cyc;
    }
    inhibitIrq_ = false;
    if (sleeping_) {
        constexpr int cyc = 8;
        totalCycles_ += uint64_t(cyc);
        pendingPeriphCycles_ += cyc;
        if (!useCachedIrq4_ || pendingPeriphCycles_ >= nextPeriphEventCycles_)
            flushPeripherals();
        return cyc;
    }

    uint32_t opPc = pc_;
    uint16_t w = fetch16();
    uint8_t b0 = uint8_t(w >> 8);
    uint8_t b1 = uint8_t(w & 0xFFu);
    int r1 = (b1 >> 4) & 0xF;
    int r2 = b1 & 0xF;
    int cyc = 2;

    switch (b0) {
        case 0x00: // NOP
            cyc = 2;
            break;

        case 0x01:
            if (b1 == 0x80) { // SLEEP
                sleeping_ = true;
                cyc = 2;
            } else if (b1 == 0x00) { // MOV.L memory prefix
                uint16_t w2 = fetch16();
                uint8_t b2 = uint8_t(w2 >> 8);
                uint8_t b3 = uint8_t(w2 & 0xFFu);
                int regA = (b3 >> 4) & 7;
                int regB = b3 & 7;
                bool isStore = (b3 & 0x80u) != 0;
                if (b2 == 0x69) { // MOV.L @ERs, ERd / ERs, @ERd
                    uint32_t a = getR32(regA);
                    if (isStore) { uint32_t v = getR32(regB); memWrite32(a, v); setNZV32(v); }
                    else         { uint32_t v = memRead32(a); setR32(regB, v); setNZV32(v); }
                    cyc = 6;
                } else if (b2 == 0x6D) { // MOV.L @ERs+, ERd / ERs, @-ERd
                    if (isStore) {
                        uint32_t v = getR32(regB);
                        uint32_t a = (getR32(regA) - 4u) & 0x00FFFFFFu;
                        setR32(regA, a);
                        memWrite32(a, v);
                        setNZV32(v);
                    } else {
                        uint32_t a = getR32(regA);
                        uint32_t v = memRead32(a);
                        setR32(regA, (a + 4u) & 0x00FFFFFFu);
                        setR32(regB, v);
                        setNZV32(v);
                    }
                    cyc = 8;
                } else if (b2 == 0x6F) { // MOV.L @(d:16, ERs), ERd / ERs, @(d:16, ERd)
                    int32_t disp = int16_t(fetch16());
                    uint32_t a = uint32_t(int32_t(getR32(regA)) + disp) & 0x00FFFFFFu;
                    if (isStore) { uint32_t v = getR32(regB); memWrite32(a, v); setNZV32(v); }
                    else         { uint32_t v = memRead32(a); setR32(regB, v); setNZV32(v); }
                    cyc = 8;
                } else if (b2 == 0x6B) { // MOV.L @aa:16/:24
                    uint32_t a = ((b3 & 0x70u) == 0x00u)
                        ? (uint32_t(int32_t(int16_t(fetch16()))) & 0x00FFFFFFu)
                        : (fetch32() & 0x00FFFFFFu);
                    if (isStore) { uint32_t v = getR32(regB); memWrite32(a, v); setNZV32(v); }
                    else         { uint32_t v = memRead32(a); setR32(regB, v); setNZV32(v); }
                    cyc = 8;
                } else if (b2 == 0x78) { // MOV.L @(d:24, ERs), ERd / ERs, @(d:24, ERd)
                    uint16_t w3 = fetch16();
                    uint32_t disp = fetch32();
                    int dstReg = w3 & 7;
                    bool st = (w3 & 0x80u) != 0;
                    uint32_t a = (getR32(regA) + disp) & 0x00FFFFFFu;
                    if (st) { uint32_t v = getR32(dstReg); memWrite32(a, v); setNZV32(v); }
                    else    { uint32_t v = memRead32(a); setR32(dstReg, v); setNZV32(v); }
                    cyc = 10;
                } else {
                    ++unknownOpCount_; lastUnknownPc_ = opPc; lastUnknownOp_ = w2;
                }
            } else if (b1 == 0xC0) { // MULXS
                uint16_t w2 = fetch16();
                uint8_t b2 = uint8_t(w2 >> 8), b3 = uint8_t(w2 & 0xFFu);
                if (b2 == 0x50) { // MULXS.B Rs, Rd
                    int16_t res = int16_t(int8_t(getR8(b3 >> 4))) * int16_t(int8_t(getR16(b3 & 15) & 0xFF));
                    setR16(b3 & 15, uint16_t(res));
                    ccr_ = uint8_t((ccr_ & ~(kFlagN | kFlagZ)) | (res < 0 ? kFlagN : 0) | (res == 0 ? kFlagZ : 0));
                    cyc = 16;
                } else if (b2 == 0x52) { // MULXS.W Rs, ERd
                    int32_t res = int32_t(int16_t(getR16(b3 >> 4))) * int32_t(int16_t(getR32(b3 & 7) & 0xFFFF));
                    setR32(b3 & 7, uint32_t(res));
                    ccr_ = uint8_t((ccr_ & ~(kFlagN | kFlagZ)) | (res < 0 ? kFlagN : 0) | (res == 0 ? kFlagZ : 0));
                    cyc = 24;
                }
            } else if (b1 == 0xD0) { // DIVXS
                uint16_t w2 = fetch16();
                uint8_t b2 = uint8_t(w2 >> 8), b3 = uint8_t(w2 & 0xFFu);
                if (b2 == 0x51) { // DIVXS.B Rs, Rd
                    int8_t src = int8_t(getR8(b3 >> 4));
                    int16_t dst = int16_t(getR16(b3 & 15));
                    bool neg = ((dst < 0) ^ (src < 0));
                    if (src != 0) {
                        int16_t q = dst / src;
                        int16_t rem = dst % src;
                        setR16(b3 & 15, uint16_t((uint16_t(uint8_t(rem)) << 8) | uint8_t(q)));
                        ccr_ = uint8_t((ccr_ & ~(kFlagN | kFlagZ)) | (neg ? kFlagN : 0)); // H8/300H DIVXS: Z=1 iff divisor==0
                    } else {
                        ccr_ = uint8_t((ccr_ & ~kFlagN) | kFlagZ);
                    }
                    cyc = 16;
                } else if (b2 == 0x53) { // DIVXS.W Rs, ERd
                    int16_t src = int16_t(getR16(b3 >> 4));
                    int32_t dst = int32_t(getR32(b3 & 7));
                    bool neg = ((dst < 0) ^ (src < 0));
                    if (src != 0) {
                        int64_t q = int64_t(dst) / int64_t(src);
                        int64_t rem = int64_t(dst) % int64_t(src);
                        setR32(b3 & 7, (uint32_t(uint16_t(rem)) << 16) | uint16_t(q));
                        ccr_ = uint8_t((ccr_ & ~(kFlagN | kFlagZ)) | (neg ? kFlagN : 0)); // H8/300H DIVXS: Z=1 iff divisor==0
                    } else {
                        ccr_ = uint8_t((ccr_ & ~kFlagN) | kFlagZ);
                    }
                    cyc = 24;
                }
            } else if (b1 == 0xF0) { // OR.L / XOR.L / AND.L ERs, ERd
                uint16_t w2 = fetch16();
                uint8_t b2 = uint8_t(w2 >> 8), b3 = uint8_t(w2 & 0xFFu);
                uint32_t s = getR32((b3 >> 4) & 7);
                uint32_t d = getR32(b3 & 7);
                uint32_t r = d;
                if (b2 == 0x64) r = d | s;
                else if (b2 == 0x65) r = d ^ s;
                else if (b2 == 0x66) r = d & s;
                setR32(b3 & 7, r);
                setNZV32(r);
                cyc = 4;
            } else if (b1 == 0x40) { // STC/LDC CCR, @...
                uint16_t w2 = fetch16();
                uint8_t b2 = uint8_t(w2 >> 8), b3 = uint8_t(w2 & 0xFFu);
                bool isLdc = (b3 & 0x80u) == 0;
                uint32_t addr = 0;
                if (b2 == 0x69) addr = getR32((b3 >> 4) & 7);
                else if (b2 == 0x6F) addr = uint32_t(int32_t(getR32((b3 >> 4) & 7)) + int16_t(fetch16())) & 0x00FFFFFFu;
                else if (b2 == 0x6B) addr = ((b3 & 0x70u) == 0) ? (uint32_t(int32_t(int16_t(fetch16()))) & 0x00FFFFFFu) : (fetch32() & 0x00FFFFFFu);
                else if (b2 == 0x6D) {
                    int ra = (b3 >> 4) & 7;
                    if (isLdc) { addr = getR32(ra); setR32(ra, (addr + 2u) & 0x00FFFFFFu); }
                    else       { addr = (getR32(ra) - 2u) & 0x00FFFFFFu; setR32(ra, addr); }
                }
                if (isLdc) { ccr_ = uint8_t(memRead16(addr) >> 8); inhibitIrq_ = true; irqMaybePending_ = true; }
                else       memWrite16(addr, uint16_t((uint16_t(ccr_) << 8) | ccr_));
                cyc = 6;
            } else {
                ++unknownOpCount_; lastUnknownPc_ = opPc; lastUnknownOp_ = w;
            }
            break;

        case 0x02: setR8(r2, ccr_); break; // STC CCR, Rd
        case 0x03: ccr_ = getR8(r2); inhibitIrq_ = true; irqMaybePending_ = true; break; // LDC Rs, CCR
        case 0x04: ccr_ |= b1;       inhibitIrq_ = true; irqMaybePending_ = true; break; // ORC #imm, CCR
        case 0x05: ccr_ ^= b1;       inhibitIrq_ = true; irqMaybePending_ = true; break; // XORC #imm, CCR
        case 0x06: ccr_ &= b1;       inhibitIrq_ = true; irqMaybePending_ = true; break; // ANDC #imm, CCR
        case 0x07: ccr_ = b1;        inhibitIrq_ = true; irqMaybePending_ = true; break; // LDC #imm, CCR

        case 0x08: setR8(r2, aluAdd8(getR8(r2), getR8(r1), false)); break; // ADD.B
        case 0x09: setR16(r2, aluAdd16(getR16(r2), getR16(r1))); break; // ADD.W
        case 0x0A:
            if (r1 & 8) { setR32(r2 & 7, aluAdd32(getR32(r2 & 7), getR32(r1 & 7))); } // ADD.L
            else { // INC.B
                uint8_t old = getR8(r2);
                uint8_t r = uint8_t(old + 1u);
                setR8(r2, r);
                ccr_ = uint8_t((ccr_ & ~(kFlagN | kFlagZ | kFlagV)) | ((r & 0x80u) ? kFlagN : 0) | (r == 0 ? kFlagZ : 0) | (old == 0x7Fu ? kFlagV : 0));
            }
            break;
        case 0x0B: // ADDS / INC.W / INC.L
            if (r1 == 0) setR32(r2 & 7, getR32(r2 & 7) + 1u);
            else if (r1 == 8) setR32(r2 & 7, getR32(r2 & 7) + 2u);
            else if (r1 == 9) setR32(r2 & 7, getR32(r2 & 7) + 4u);
            else if (r1 == 5 || r1 == 0xD) {
                uint16_t inc = (r1 == 5) ? 1u : 2u;
                uint16_t old = getR16(r2);
                uint16_t r = uint16_t(old + inc);
                setR16(r2, r);
                bool v = (old < 0x8000u && r >= 0x8000u);
                ccr_ = uint8_t((ccr_ & ~(kFlagN | kFlagZ | kFlagV)) | ((r & 0x8000u) ? kFlagN : 0) | (r == 0 ? kFlagZ : 0) | (v ? kFlagV : 0));
            } else if (r1 == 7 || r1 == 0xF) {
                uint32_t inc = (r1 == 7) ? 1u : 2u;
                uint32_t old = getR32(r2 & 7);
                uint32_t r = old + inc;
                setR32(r2 & 7, r);
                bool v = (old < 0x80000000u && r >= 0x80000000u);
                ccr_ = uint8_t((ccr_ & ~(kFlagN | kFlagZ | kFlagV)) | ((r & 0x80000000u) ? kFlagN : 0) | (r == 0 ? kFlagZ : 0) | (v ? kFlagV : 0));
            }
            break;

        case 0x0C: { uint8_t v = getR8(r1); setR8(r2, v); setNZV8(v); break; } // MOV.B
        case 0x0D: { uint16_t v = getR16(r1); setR16(r2, v); setNZV16(v); break; } // MOV.W
        case 0x0E: setR8(r2, aluAdd8(getR8(r2), getR8(r1), true)); break; // ADDX
        case 0x0F:
            if (r1 & 8) { uint32_t v = getR32(r1 & 7); setR32(r2 & 7, v); setNZV32(v); } // MOV.L
            else { // DAA
                uint8_t v = getR8(r2);
                uint8_t adj = 0;
                bool c = (ccr_ & kFlagC) != 0;
                bool h = (ccr_ & kFlagH) != 0;
                if (h || (v & 0x0Fu) > 9) adj |= 0x06u;
                if (c || v > 0x99u || (v > 0x8Fu && (v & 0x0Fu) > 9)) { adj |= 0x60u; c = true; }
                uint16_t sum = uint16_t(v) + adj;
                if (sum > 0xFFu) c = true;
                uint8_t r8 = uint8_t(sum);
                setR8(r2, r8);
                ccr_ = uint8_t((ccr_ & ~(kFlagN | kFlagZ | kFlagC)) | ((r8 & 0x80u) ? kFlagN : 0) | (r8 == 0 ? kFlagZ : 0) | (c ? kFlagC : 0));
            }
            break;

        case 0x10: // SHLL / SHAL
            switch (r1) {
                case 0: case 8: {
                    uint8_t v = getR8(r2);
                    uint8_t r = uint8_t(v << 1);
                    setR8(r2, r);
                    bool c = (v & 0x80u) != 0;
                    bool ov = (r1 == 8) && (((v ^ r) & 0x80u) != 0);
                    ccr_ = uint8_t((ccr_ & ~(kFlagN | kFlagZ | kFlagV | kFlagC)) | ((r & 0x80u) ? kFlagN : 0) | (r == 0 ? kFlagZ : 0) | (ov ? kFlagV : 0) | (c ? kFlagC : 0));
                    break;
                }
                case 1: case 9: {
                    uint16_t v = getR16(r2);
                    uint16_t r = uint16_t(v << 1);
                    setR16(r2, r);
                    bool c = (v & 0x8000u) != 0;
                    bool ov = (r1 == 9) && (((v ^ r) & 0x8000u) != 0);
                    ccr_ = uint8_t((ccr_ & ~(kFlagN | kFlagZ | kFlagV | kFlagC)) | ((r & 0x8000u) ? kFlagN : 0) | (r == 0 ? kFlagZ : 0) | (ov ? kFlagV : 0) | (c ? kFlagC : 0));
                    break;
                }
                case 3: case 0xB: {
                    uint32_t v = getR32(r2 & 7);
                    uint32_t r = v << 1;
                    setR32(r2 & 7, r);
                    bool c = (v & 0x80000000u) != 0;
                    bool ov = (r1 == 0xB) && (((v ^ r) & 0x80000000u) != 0);
                    ccr_ = uint8_t((ccr_ & ~(kFlagN | kFlagZ | kFlagV | kFlagC)) | ((r & 0x80000000u) ? kFlagN : 0) | (r == 0 ? kFlagZ : 0) | (ov ? kFlagV : 0) | (c ? kFlagC : 0));
                    break;
                }
                default: break;
            }
            break;

        case 0x11: // SHLR / SHAR
            switch (r1) {
                case 0: case 8: {
                    uint8_t v = getR8(r2);
                    uint8_t r = (r1 == 8) ? uint8_t(int8_t(v) >> 1) : uint8_t(v >> 1);
                    setR8(r2, r);
                    ccr_ = uint8_t((ccr_ & ~(kFlagN | kFlagZ | kFlagV | kFlagC)) | ((r & 0x80u) ? kFlagN : 0) | (r == 0 ? kFlagZ : 0) | ((v & 1u) ? kFlagC : 0));
                    break;
                }
                case 1: case 9: {
                    uint16_t v = getR16(r2);
                    uint16_t r = (r1 == 9) ? uint16_t(int16_t(v) >> 1) : uint16_t(v >> 1);
                    setR16(r2, r);
                    ccr_ = uint8_t((ccr_ & ~(kFlagN | kFlagZ | kFlagV | kFlagC)) | ((r & 0x8000u) ? kFlagN : 0) | (r == 0 ? kFlagZ : 0) | ((v & 1u) ? kFlagC : 0));
                    break;
                }
                case 3: case 0xB: {
                    uint32_t v = getR32(r2 & 7);
                    uint32_t r = (r1 == 0xB) ? uint32_t(int32_t(v) >> 1) : (v >> 1);
                    setR32(r2 & 7, r);
                    ccr_ = uint8_t((ccr_ & ~(kFlagN | kFlagZ | kFlagV | kFlagC)) | ((r & 0x80000000u) ? kFlagN : 0) | (r == 0 ? kFlagZ : 0) | ((v & 1u) ? kFlagC : 0));
                    break;
                }
                default: break;
            }
            break;

        case 0x12: // ROTXL / ROTL
            switch (r1) {
                case 0: case 8: {
                    uint8_t v = getR8(r2);
                    uint8_t cin = (r1 == 0) ? (ccr_ & kFlagC) : ((v >> 7) & 1u);
                    uint8_t r = uint8_t((v << 1) | cin);
                    setR8(r2, r);
                    ccr_ = uint8_t((ccr_ & ~(kFlagN | kFlagZ | kFlagV | kFlagC)) | ((r & 0x80u) ? kFlagN : 0) | (r == 0 ? kFlagZ : 0) | ((v & 0x80u) ? kFlagC : 0));
                    break;
                }
                case 1: case 9: {
                    uint16_t v = getR16(r2);
                    uint16_t cin = (r1 == 1) ? (ccr_ & kFlagC) : ((v >> 15) & 1u);
                    uint16_t r = uint16_t((v << 1) | cin);
                    setR16(r2, r);
                    ccr_ = uint8_t((ccr_ & ~(kFlagN | kFlagZ | kFlagV | kFlagC)) | ((r & 0x8000u) ? kFlagN : 0) | (r == 0 ? kFlagZ : 0) | ((v & 0x8000u) ? kFlagC : 0));
                    break;
                }
                case 3: case 0xB: {
                    uint32_t v = getR32(r2 & 7);
                    uint32_t cin = (r1 == 3) ? (ccr_ & kFlagC) : ((v >> 31) & 1u);
                    uint32_t r = (v << 1) | cin;
                    setR32(r2 & 7, r);
                    ccr_ = uint8_t((ccr_ & ~(kFlagN | kFlagZ | kFlagV | kFlagC)) | ((r & 0x80000000u) ? kFlagN : 0) | (r == 0 ? kFlagZ : 0) | ((v & 0x80000000u) ? kFlagC : 0));
                    break;
                }
                default: break;
            }
            break;

        case 0x13: // ROTXR / ROTR
            switch (r1) {
                case 0: case 8: {
                    uint8_t v = getR8(r2);
                    uint8_t cin = (r1 == 0) ? ((ccr_ & kFlagC) ? 0x80u : 0u) : ((v & 1u) ? 0x80u : 0u);
                    uint8_t r = uint8_t((v >> 1) | cin);
                    setR8(r2, r);
                    ccr_ = uint8_t((ccr_ & ~(kFlagN | kFlagZ | kFlagV | kFlagC)) | ((r & 0x80u) ? kFlagN : 0) | (r == 0 ? kFlagZ : 0) | ((v & 1u) ? kFlagC : 0));
                    break;
                }
                case 1: case 9: {
                    uint16_t v = getR16(r2);
                    uint16_t cin = (r1 == 1) ? ((ccr_ & kFlagC) ? 0x8000u : 0u) : ((v & 1u) ? 0x8000u : 0u);
                    uint16_t r = uint16_t((v >> 1) | cin);
                    setR16(r2, r);
                    ccr_ = uint8_t((ccr_ & ~(kFlagN | kFlagZ | kFlagV | kFlagC)) | ((r & 0x8000u) ? kFlagN : 0) | (r == 0 ? kFlagZ : 0) | ((v & 1u) ? kFlagC : 0));
                    break;
                }
                case 3: case 0xB: {
                    uint32_t v = getR32(r2 & 7);
                    uint32_t cin = (r1 == 3) ? ((ccr_ & kFlagC) ? 0x80000000u : 0u) : ((v & 1u) ? 0x80000000u : 0u);
                    uint32_t r = (v >> 1) | cin;
                    setR32(r2 & 7, r);
                    ccr_ = uint8_t((ccr_ & ~(kFlagN | kFlagZ | kFlagV | kFlagC)) | ((r & 0x80000000u) ? kFlagN : 0) | (r == 0 ? kFlagZ : 0) | ((v & 1u) ? kFlagC : 0));
                    break;
                }
                default: break;
            }
            break;

        case 0x14: { uint8_t r = uint8_t(getR8(r2) | getR8(r1)); setR8(r2, r); setNZV8(r); break; } // OR.B
        case 0x15: { uint8_t r = uint8_t(getR8(r2) ^ getR8(r1)); setR8(r2, r); setNZV8(r); break; } // XOR.B
        case 0x16: { uint8_t r = uint8_t(getR8(r2) & getR8(r1)); setR8(r2, r); setNZV8(r); break; } // AND.B
        case 0x17: // NOT / EXTU / NEG / EXTS
            switch (r1) {
                case 0: { uint8_t r = uint8_t(~getR8(r2)); setR8(r2, r); setNZV8(r); break; }
                case 1: { uint16_t r = uint16_t(~getR16(r2)); setR16(r2, r); setNZV16(r); break; }
                case 3: { uint32_t r = ~getR32(r2 & 7); setR32(r2 & 7, r); setNZV32(r); break; }
                case 5: { uint16_t r = uint16_t(getR16(r2) & 0xFFu); setR16(r2, r); setNZV16(r); break; }
                case 7: { uint32_t r = getR32(r2 & 7) & 0xFFFFu; setR32(r2 & 7, r); setNZV32(r); break; }
                case 8: { setR8(r2, aluSub8(0, getR8(r2), false)); break; }
                case 9: { setR16(r2, aluSub16(0, getR16(r2))); break; }
                case 0xB: { setR32(r2 & 7, aluSub32(0, getR32(r2 & 7))); break; }
                case 0xD: { uint16_t r = uint16_t(int16_t(int8_t(getR16(r2) & 0xFFu))); setR16(r2, r); setNZV16(r); break; }
                case 0xF: { uint32_t r = uint32_t(int32_t(int16_t(getR32(r2 & 7) & 0xFFFFu))); setR32(r2 & 7, r); setNZV32(r); break; }
                default: break;
            }
            break;

        case 0x18: setR8(r2, aluSub8(getR8(r2), getR8(r1), false)); break; // SUB.B
        case 0x19: setR16(r2, aluSub16(getR16(r2), getR16(r1))); break; // SUB.W
        case 0x1A:
            if (r1 & 8) { setR32(r2 & 7, aluSub32(getR32(r2 & 7), getR32(r1 & 7))); } // SUB.L
            else { // DEC.B
                uint8_t old = getR8(r2);
                uint8_t r = uint8_t(old - 1u);
                setR8(r2, r);
                ccr_ = uint8_t((ccr_ & ~(kFlagN | kFlagZ | kFlagV)) | ((r & 0x80u) ? kFlagN : 0) | (r == 0 ? kFlagZ : 0) | (old == 0x80u ? kFlagV : 0));
            }
            break;
        case 0x1B: // SUBS / DEC.W / DEC.L
            if (r1 == 0) setR32(r2 & 7, getR32(r2 & 7) - 1u);
            else if (r1 == 8) setR32(r2 & 7, getR32(r2 & 7) - 2u);
            else if (r1 == 9) setR32(r2 & 7, getR32(r2 & 7) - 4u);
            else if (r1 == 5 || r1 == 0xD) {
                uint16_t dec = (r1 == 5) ? 1u : 2u;
                uint16_t old = getR16(r2);
                uint16_t r = uint16_t(old - dec);
                setR16(r2, r);
                bool v = (old >= 0x8000u && r < 0x8000u);
                ccr_ = uint8_t((ccr_ & ~(kFlagN | kFlagZ | kFlagV)) | ((r & 0x8000u) ? kFlagN : 0) | (r == 0 ? kFlagZ : 0) | (v ? kFlagV : 0));
            } else if (r1 == 7 || r1 == 0xF) {
                uint32_t dec = (r1 == 7) ? 1u : 2u;
                uint32_t old = getR32(r2 & 7);
                uint32_t r = old - dec;
                setR32(r2 & 7, r);
                bool v = (old >= 0x80000000u && r < 0x80000000u);
                ccr_ = uint8_t((ccr_ & ~(kFlagN | kFlagZ | kFlagV)) | ((r & 0x80000000u) ? kFlagN : 0) | (r == 0 ? kFlagZ : 0) | (v ? kFlagV : 0));
            }
            break;

        case 0x1C: aluSub8(getR8(r2), getR8(r1), false); break; // CMP.B
        case 0x1D: aluSub16(getR16(r2), getR16(r1)); break; // CMP.W
        case 0x1E: setR8(r2, aluSub8(getR8(r2), getR8(r1), true)); break; // SUBX
        case 0x1F:
            if (r1 & 8) { aluSub32(getR32(r2 & 7), getR32(r1 & 7)); } // CMP.L
            else { // DAS
                uint8_t v = getR8(r2);
                bool c = (ccr_ & kFlagC) != 0;
                bool h = (ccr_ & kFlagH) != 0;
                uint8_t adj = 0;
                if (h) adj |= 0x06u;
                if (c) adj |= 0x60u;
                uint8_t r8 = uint8_t(v - adj);
                setR8(r2, r8);
                ccr_ = uint8_t((ccr_ & ~(kFlagN | kFlagZ)) | ((r8 & 0x80u) ? kFlagN : 0) | (r8 == 0 ? kFlagZ : 0));
            }
            break;

        // 0x20..0x2F: MOV.B @aa:8, Rd
        case 0x20: case 0x21: case 0x22: case 0x23:
        case 0x24: case 0x25: case 0x26: case 0x27:
        case 0x28: case 0x29: case 0x2A: case 0x2B:
        case 0x2C: case 0x2D: case 0x2E: case 0x2F: {
            uint8_t v = memRead8(0x00FFFF00u | b1);
            setR8(b0 & 0xF, v);
            setNZV8(v);
            cyc = 4;
            break;
        }

        // 0x30..0x3F: MOV.B Rs, @aa:8
        case 0x30: case 0x31: case 0x32: case 0x33:
        case 0x34: case 0x35: case 0x36: case 0x37:
        case 0x38: case 0x39: case 0x3A: case 0x3B:
        case 0x3C: case 0x3D: case 0x3E: case 0x3F: {
            uint8_t v = getR8(b0 & 0xF);
            memWrite8(0x00FFFF00u | b1, v);
            setNZV8(v);
            cyc = 4;
            break;
        }

        // 0x40..0x4F: Bcc d:8
        case 0x40: case 0x41: case 0x42: case 0x43:
        case 0x44: case 0x45: case 0x46: case 0x47:
        case 0x48: case 0x49: case 0x4A: case 0x4B:
        case 0x4C: case 0x4D: case 0x4E: case 0x4F:
            if (evalCond(b0 & 0xF)) {
                pc_ = uint32_t(int32_t(pc_) + int8_t(b1)) & 0x00FFFFFFu;
            }
            cyc = 4;
            break;

        case 0x50: { // MULXU.B Rs, Rd
            uint16_t res = uint16_t(getR8(r1)) * uint16_t(getR16(r2) & 0xFFu);
            setR16(r2, res);
            cyc = 14;
            break;
        }
        case 0x51: { // DIVXU.B Rs, Rd
            uint8_t src = getR8(r1);
            uint16_t dst = getR16(r2);
            ccr_ = uint8_t((ccr_ & ~(kFlagN | kFlagZ)) | ((src & 0x80u) ? kFlagN : 0) | (src == 0 ? kFlagZ : 0));
            if (src != 0) {
                uint8_t q = uint8_t(dst / src);
                uint8_t rem = uint8_t(dst % src);
                setR16(r2, uint16_t((uint16_t(rem) << 8) | q));
            }
            cyc = 14;
            break;
        }
        case 0x52: { // MULXU.W Rs, ERd
            uint32_t res = uint32_t(getR16(r1)) * uint32_t(getR32(r2 & 7) & 0xFFFFu);
            setR32(r2 & 7, res);
            cyc = 22;
            break;
        }
        case 0x53: { // DIVXU.W Rs, ERd
            uint16_t src = getR16(r1);
            uint32_t dst = getR32(r2 & 7);
            ccr_ = uint8_t((ccr_ & ~(kFlagN | kFlagZ)) | ((src & 0x8000u) ? kFlagN : 0) | (src == 0 ? kFlagZ : 0));
            if (src != 0) {
                uint16_t q = uint16_t(dst / src);
                uint16_t rem = uint16_t(dst % src);
                setR32(r2 & 7, (uint32_t(rem) << 16) | q);
            }
            cyc = 22;
            break;
        }
        case 0x54: // RTS
            pc_ = pop32() & 0x00FFFFFFu;
            cyc = 10;
            break;
        case 0x55: // BSR d:8
            push32(pc_);
            pc_ = uint32_t(int32_t(pc_) + int8_t(b1)) & 0x00FFFFFFu;
            cyc = 8;
            break;
        case 0x56: { // RTE
            uint32_t frame = pop32();
            ccr_ = uint8_t(frame >> 24);
            pc_  = frame & 0x00FFFFFFu;
            irqMaybePending_ = true;
            cyc = 10;
            break;
        }
        case 0x57: // TRAPA #imm2
            takeInterrupt(8 + ((b1 >> 4) & 3));
            cyc = 16;
            break;
        case 0x58: { // Bcc d:16
            int16_t disp = int16_t(fetch16());
            if (evalCond(r1)) {
                pc_ = uint32_t(int32_t(pc_) + disp) & 0x00FFFFFFu;
            }
            cyc = 6;
            break;
        }
        case 0x59: pc_ = getR32(r1 & 7) & 0x00FFFFFFu; cyc = 4; break; // JMP @ERn
        case 0x5A: { uint16_t lo = fetch16(); pc_ = (uint32_t(b1) << 16) | lo; cyc = 6; break; } // JMP @aa:24
        case 0x5B: pc_ = memRead32(uint32_t(b1)) & 0x00FFFFFFu; cyc = 8; break; // JMP @@aa:8
        case 0x5C: { int16_t disp = int16_t(fetch16()); push32(pc_); pc_ = uint32_t(int32_t(pc_) + disp) & 0x00FFFFFFu; cyc = 8; break; } // BSR d:16
        case 0x5D: { uint32_t target = getR32(r1 & 7) & 0x00FFFFFFu; push32(pc_); pc_ = target; cyc = 8; break; } // JSR @ERn
        case 0x5E: { uint16_t lo = fetch16(); uint32_t target = (uint32_t(b1) << 16) | lo; push32(pc_); pc_ = target; cyc = 8; break; } // JSR @aa:24
        case 0x5F: { uint32_t target = memRead32(uint32_t(b1)) & 0x00FFFFFFu; push32(pc_); pc_ = target; cyc = 10; break; } // JSR @@aa:8

        case 0x60: setR8(r2, uint8_t(getR8(r2) | (1u << (getR8(r1) & 7)))); break; // BSET Rn, Rd
        case 0x61: setR8(r2, uint8_t(getR8(r2) ^ (1u << (getR8(r1) & 7)))); break; // BNOT Rn, Rd
        case 0x62: setR8(r2, uint8_t(getR8(r2) & ~(1u << (getR8(r1) & 7)))); break; // BCLR Rn, Rd
        case 0x63: // BTST Rn, Rd
            if (getR8(r2) & (1u << (getR8(r1) & 7))) ccr_ &= ~kFlagZ; else ccr_ |= kFlagZ;
            break;
        case 0x64: { uint16_t r = uint16_t(getR16(r2) | getR16(r1)); setR16(r2, r); setNZV16(r); break; } // OR.W
        case 0x65: { uint16_t r = uint16_t(getR16(r2) ^ getR16(r1)); setR16(r2, r); setNZV16(r); break; } // XOR.W
        case 0x66: { uint16_t r = uint16_t(getR16(r2) & getR16(r1)); setR16(r2, r); setNZV16(r); break; } // AND.W
        case 0x67: { // BST / BIST #imm3, Rd
            bool c = (ccr_ & kFlagC) != 0;
            if (r1 & 8) c = !c;
            uint8_t m = uint8_t(1u << (r1 & 7));
            uint8_t v = getR8(r2);
            if (c) v |= m; else v &= ~m;
            setR8(r2, v);
            break;
        }
        case 0x68: { // MOV.B @ERs, Rd / Rs, @ERd
            uint32_t a = getR32(r1 & 7);
            if (r1 & 8) { uint8_t v = getR8(r2); memWrite8(a, v); setNZV8(v); }
            else        { uint8_t v = memRead8(a); setR8(r2, v); setNZV8(v); }
            cyc = 4;
            break;
        }
        case 0x69: { // MOV.W @ERs, Rd / Rs, @ERd
            uint32_t a = getR32(r1 & 7);
            if (r1 & 8) { uint16_t v = getR16(r2); memWrite16(a, v); setNZV16(v); }
            else        { uint16_t v = memRead16(a); setR16(r2, v); setNZV16(v); }
            cyc = 4;
            break;
        }
        case 0x6A: { // MOV.B @aa:16/:24 or bit ops @aa:16/:24
            int mode = r1 & 7;
            if (mode == 0 || mode == 2) {
                uint32_t a = (mode == 0)
                    ? (uint32_t(int32_t(int16_t(fetch16()))) & 0x00FFFFFFu)
                    : (fetch32() & 0x00FFFFFFu);
                if (r1 & 8) { uint8_t v = getR8(r2); memWrite8(a, v); setNZV8(v); }
                else        { uint8_t v = memRead8(a); setR8(r2, v); setNZV8(v); }
                cyc = (mode == 0) ? 4 : 6;
            } else if (mode == 4) { // MOVFPE / MOVTPE (treat as normal byte access)
                uint32_t a = uint32_t(int32_t(int16_t(fetch16()))) & 0x00FFFFFFu;
                if (r1 & 8) { uint8_t v = getR8(r2); memWrite8(a, v); setNZV8(v); }
                else        { uint8_t v = memRead8(a); setR8(r2, v); setNZV8(v); }
                cyc = 4;
            } else {
                ++unknownOpCount_; lastUnknownPc_ = opPc; lastUnknownOp_ = w;
            }
            break;
        }
        case 0x6B: { // MOV.W @aa:16/:24
            int mode = r1 & 7;
            uint32_t a = (mode == 0)
                ? (uint32_t(int32_t(int16_t(fetch16()))) & 0x00FFFFFFu)
                : (fetch32() & 0x00FFFFFFu);
            if (r1 & 8) { uint16_t v = getR16(r2); memWrite16(a, v); setNZV16(v); }
            else        { uint16_t v = memRead16(a); setR16(r2, v); setNZV16(v); }
            cyc = (mode == 0) ? 4 : 6;
            break;
        }
        case 0x6C: { // MOV.B @ERs+, Rd / Rs, @-ERd
            int ra = r1 & 7;
            if (r1 & 8) {
                uint8_t v = getR8(r2);
                uint32_t a = (getR32(ra) - 1u) & 0x00FFFFFFu;
                setR32(ra, a);
                memWrite8(a, v);
                setNZV8(v);
            } else {
                uint32_t a = getR32(ra);
                uint8_t v = memRead8(a);
                setR32(ra, (a + 1u) & 0x00FFFFFFu);
                setR8(r2, v);
                setNZV8(v);
            }
            cyc = 6;
            break;
        }
        case 0x6D: { // MOV.W @ERs+, Rd / Rs, @-ERd
            int ra = r1 & 7;
            if (r1 & 8) {
                uint16_t v = getR16(r2);
                uint32_t a = (getR32(ra) - 2u) & 0x00FFFFFFu;
                setR32(ra, a);
                memWrite16(a, v);
                setNZV16(v);
            } else {
                uint32_t a = getR32(ra);
                uint16_t v = memRead16(a);
                setR32(ra, (a + 2u) & 0x00FFFFFFu);
                setR16(r2, v);
                setNZV16(v);
            }
            cyc = 6;
            break;
        }
        case 0x6E: { // MOV.B @(d:16, ERs), Rd / Rs, @(d:16, ERd)
            int32_t disp = int16_t(fetch16());
            uint32_t a = uint32_t(int32_t(getR32(r1 & 7)) + disp) & 0x00FFFFFFu;
            if (r1 & 8) { uint8_t v = getR8(r2); memWrite8(a, v); setNZV8(v); }
            else        { uint8_t v = memRead8(a); setR8(r2, v); setNZV8(v); }
            cyc = 6;
            break;
        }
        case 0x6F: { // MOV.W @(d:16, ERs), Rd / Rs, @(d:16, ERd)
            int32_t disp = int16_t(fetch16());
            uint32_t a = uint32_t(int32_t(getR32(r1 & 7)) + disp) & 0x00FFFFFFu;
            if (r1 & 8) { uint16_t v = getR16(r2); memWrite16(a, v); setNZV16(v); }
            else        { uint16_t v = memRead16(a); setR16(r2, v); setNZV16(v); }
            cyc = 6;
            break;
        }

        case 0x70: setR8(r2, uint8_t(getR8(r2) | (1u << (r1 & 7)))); break; // BSET #imm3, Rd
        case 0x71: setR8(r2, uint8_t(getR8(r2) ^ (1u << (r1 & 7)))); break; // BNOT #imm3, Rd
        case 0x72: setR8(r2, uint8_t(getR8(r2) & ~(1u << (r1 & 7)))); break; // BCLR #imm3, Rd
        case 0x73: if (getR8(r2) & (1u << (r1 & 7))) ccr_ &= ~kFlagZ; else ccr_ |= kFlagZ; break; // BTST #imm3, Rd
        case 0x74: { bool b = (getR8(r2) & (1u << (r1 & 7))) != 0; if (r1 & 8) b = !b; if (b) ccr_ |= kFlagC; break; } // BOR/BIOR
        case 0x75: { bool b = (getR8(r2) & (1u << (r1 & 7))) != 0; if (r1 & 8) b = !b; if (b) ccr_ ^= kFlagC; break; } // BXOR/BIXOR
        case 0x76: { bool b = (getR8(r2) & (1u << (r1 & 7))) != 0; if (r1 & 8) b = !b; if (!b) ccr_ &= ~kFlagC; break; } // BAND/BIAND
        case 0x77: { bool b = (getR8(r2) & (1u << (r1 & 7))) != 0; if (r1 & 8) b = !b; if (b) ccr_ |= kFlagC; else ccr_ &= ~kFlagC; break; } // BLD/BILD

        case 0x78: { // MOV.B/W @(d:24, ERs), Rd / Rs, @(d:24, ERd)
            uint16_t w2 = fetch16();
            uint32_t disp = fetch32();
            uint8_t b2 = uint8_t(w2 >> 8), b3 = uint8_t(w2 & 0xFFu);
            uint32_t a = (getR32(r1 & 7) + disp) & 0x00FFFFFFu;
            int reg = b3 & 0xF;
            bool st = (b3 & 0x80u) != 0;
            if (b2 == 0x6A) {
                if (st) { uint8_t v = getR8(reg); memWrite8(a, v); setNZV8(v); }
                else    { uint8_t v = memRead8(a); setR8(reg, v); setNZV8(v); }
            } else if (b2 == 0x6B) {
                if (st) { uint16_t v = getR16(reg); memWrite16(a, v); setNZV16(v); }
                else    { uint16_t v = memRead16(a); setR16(reg, v); setNZV16(v); }
            }
            cyc = 8;
            break;
        }
        case 0x79: { // MOV/ADD/CMP/SUB/OR/XOR/AND.W #imm16, Rd
            uint16_t imm = fetch16();
            switch (r1) {
                case 0: setR16(r2, imm); setNZV16(imm); break;
                case 1: setR16(r2, aluAdd16(getR16(r2), imm)); break;
                case 2: aluSub16(getR16(r2), imm); break;
                case 3: setR16(r2, aluSub16(getR16(r2), imm)); break;
                case 4: { uint16_t r = uint16_t(getR16(r2) | imm); setR16(r2, r); setNZV16(r); break; }
                case 5: { uint16_t r = uint16_t(getR16(r2) ^ imm); setR16(r2, r); setNZV16(r); break; }
                case 6: { uint16_t r = uint16_t(getR16(r2) & imm); setR16(r2, r); setNZV16(r); break; }
                default: break;
            }
            cyc = 4;
            break;
        }
        case 0x7A: { // MOV/ADD/CMP/SUB/OR/XOR/AND.L #imm32, ERd
            uint32_t imm = fetch32();
            int rd = r2 & 7;
            switch (r1) {
                case 0: setR32(rd, imm); setNZV32(imm); break;
                case 1: setR32(rd, aluAdd32(getR32(rd), imm)); break;
                case 2: aluSub32(getR32(rd), imm); break;
                case 3: setR32(rd, aluSub32(getR32(rd), imm)); break;
                case 4: { uint32_t r = getR32(rd) | imm; setR32(rd, r); setNZV32(r); break; }
                case 5: { uint32_t r = getR32(rd) ^ imm; setR32(rd, r); setNZV32(r); break; }
                case 6: { uint32_t r = getR32(rd) & imm; setR32(rd, r); setNZV32(r); break; }
                default: break;
            }
            cyc = 6;
            break;
        }
        case 0x7B: { // EEPMOV.B / EEPMOV.W
            uint16_t w2 = fetch16();
            if (w2 == 0x598F) {
                uint32_t cnt = (b1 == 0x5C) ? uint32_t(getR8(12)) : uint32_t(getR16(4));
                uint32_t src = getR32(5);
                uint32_t dst = getR32(6);
                for (uint32_t i = 0; i < cnt; ++i) {
                    memWrite8(dst, memRead8(src));
                    src = (src + 1u) & 0x00FFFFFFu;
                    dst = (dst + 1u) & 0x00FFFFFFu;
                }
                setR32(5, src);
                setR32(6, dst);
                if (b1 == 0x5C) setR8(12, 0);
                else            setR16(4, 0);
                cyc = 8 + int(cnt) * 4;
            } else {
                ++unknownOpCount_; lastUnknownPc_ = opPc; lastUnknownOp_ = w;
            }
            break;
        }
        case 0x7C: case 0x7D: { // Bit ops @ERd
            uint16_t w2 = fetch16();
            execBitMemOp(getR32(r1 & 7), uint8_t(w2 >> 8), uint8_t(w2 & 0xFFu));
            cyc = 8;
            break;
        }
        case 0x7E: case 0x7F: { // Bit ops @aa:8
            uint16_t w2 = fetch16();
            execBitMemOp(0x00FFFF00u | b1, uint8_t(w2 >> 8), uint8_t(w2 & 0xFFu));
            cyc = 8;
            break;
        }

        // 0x80..0xFF: 8-bit immediate ALU / MOV
        case 0x80: case 0x81: case 0x82: case 0x83:
        case 0x84: case 0x85: case 0x86: case 0x87:
        case 0x88: case 0x89: case 0x8A: case 0x8B:
        case 0x8C: case 0x8D: case 0x8E: case 0x8F:
            setR8(b0 & 0xF, aluAdd8(getR8(b0 & 0xF), b1, false));
            break;

        case 0x90: case 0x91: case 0x92: case 0x93:
        case 0x94: case 0x95: case 0x96: case 0x97:
        case 0x98: case 0x99: case 0x9A: case 0x9B:
        case 0x9C: case 0x9D: case 0x9E: case 0x9F:
            setR8(b0 & 0xF, aluAdd8(getR8(b0 & 0xF), b1, true));
            break;

        case 0xA0: case 0xA1: case 0xA2: case 0xA3:
        case 0xA4: case 0xA5: case 0xA6: case 0xA7:
        case 0xA8: case 0xA9: case 0xAA: case 0xAB:
        case 0xAC: case 0xAD: case 0xAE: case 0xAF:
            aluSub8(getR8(b0 & 0xF), b1, false);
            break;

        case 0xB0: case 0xB1: case 0xB2: case 0xB3:
        case 0xB4: case 0xB5: case 0xB6: case 0xB7:
        case 0xB8: case 0xB9: case 0xBA: case 0xBB:
        case 0xBC: case 0xBD: case 0xBE: case 0xBF:
            setR8(b0 & 0xF, aluSub8(getR8(b0 & 0xF), b1, true));
            break;

        case 0xC0: case 0xC1: case 0xC2: case 0xC3:
        case 0xC4: case 0xC5: case 0xC6: case 0xC7:
        case 0xC8: case 0xC9: case 0xCA: case 0xCB:
        case 0xCC: case 0xCD: case 0xCE: case 0xCF: {
            uint8_t r = uint8_t(getR8(b0 & 0xF) | b1);
            setR8(b0 & 0xF, r); setNZV8(r);
            break;
        }

        case 0xD0: case 0xD1: case 0xD2: case 0xD3:
        case 0xD4: case 0xD5: case 0xD6: case 0xD7:
        case 0xD8: case 0xD9: case 0xDA: case 0xDB:
        case 0xDC: case 0xDD: case 0xDE: case 0xDF: {
            uint8_t r = uint8_t(getR8(b0 & 0xF) ^ b1);
            setR8(b0 & 0xF, r); setNZV8(r);
            break;
        }

        case 0xE0: case 0xE1: case 0xE2: case 0xE3:
        case 0xE4: case 0xE5: case 0xE6: case 0xE7:
        case 0xE8: case 0xE9: case 0xEA: case 0xEB:
        case 0xEC: case 0xED: case 0xEE: case 0xEF: {
            uint8_t r = uint8_t(getR8(b0 & 0xF) & b1);
            setR8(b0 & 0xF, r); setNZV8(r);
            break;
        }

        case 0xF0: case 0xF1: case 0xF2: case 0xF3:
        case 0xF4: case 0xF5: case 0xF6: case 0xF7:
        case 0xF8: case 0xF9: case 0xFA: case 0xFB:
        case 0xFC: case 0xFD: case 0xFE: case 0xFF:
            setR8(b0 & 0xF, b1);
            setNZV8(b1);
            break;
    }

    totalCycles_ += uint64_t(cyc);
    pendingPeriphCycles_ += cyc;
    if (!useCachedIrq4_ || pendingPeriphCycles_ >= nextPeriphEventCycles_)
        flushPeripherals();
    return cyc;
}

} // namespace openan1x
