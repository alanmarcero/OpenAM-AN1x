/* SPDX-License-Identifier: MPL-2.0 */
#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <string>

namespace openan1x {

// Bit-banged HD44780 LCD Controller matching AN1x DM-board wiring:
//   Data bus D[5,4,3,2,0] = Port A DR (0xFFD3) & 0x3D
//   Data bus D[7,6,1]     = Port B DR (0xFFD6) & 0xC2
//   RS (0=cmd, 1=data)    = Port B DR (0xFFD6) bit 2
//   RW (0=write, 1=read)  = Port 9 DR (0xFFD2) bit 0
//   E  (strobe)           = Port 9 DR (0xFFD2) bit 5
//
// Custom AN1x 15-char glass DDRAM order (from ROM @ 0x0421E4):
//   Chars 0..7   -> DDRAM 0x00..0x07 (cmds 0x80..0x87)
//   Chars 8..9   -> DDRAM 0x45..0x46 (cmds 0xC5..0xC6)
//   Chars 10..14 -> DDRAM 0x40..0x44 (cmds 0xC0..0xC4)
//   Custom icon/7-seg segments -> CGRAM 0x00..0x3F (cmds 0x40..0x7F) & DDRAM 0x47 (0xC7)
class AN1xLcd {
public:
    static constexpr int kNumChars = 15;
    static constexpr uint8_t kCharDdramAddr[kNumChars] = {
        0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
        0x45, 0x46, 0x40, 0x41, 0x42, 0x43, 0x44
    };

    AN1xLcd() { reset(); }

    void reset() {
        ddram_.fill(' ');
        cgram_.fill(0);
        addr_ = 0;
        inCgram_ = false;
        increment_ = true;
        displayOn_ = false;
        cursorOn_ = false;
        blinkOn_ = false;
        port9_ = 0;
        portA_ = 0;
        portB_ = 0;
        prevE_ = false;
        writeCount_ = 0;
    }

    void onPortWrite(uint8_t sfrOff, uint8_t val) {
        if (sfrOff == 0xD3) {
            portA_ = val;
        } else if (sfrOff == 0xD6) {
            portB_ = val;
        } else if (sfrOff == 0xD2) {
            port9_ = val;
            bool e  = (val & 0x20u) != 0;
            bool rw = (val & 0x01u) != 0;
            // Latch on falling edge of E during write (RW=0)
            if (prevE_ && !e && !rw) {
                bool rs = (portB_ & 0x04u) != 0;
                uint8_t data = uint8_t((portA_ & 0x3Du) | (portB_ & 0xC2u));
                if (rs) writeData(data);
                else    writeCommand(data);
            }
            prevE_ = e;
        }
    }

    // Read busy flag when E=1, RW=1, RS=0 (DB7 = 0xFFD6 bit 7 -> 0 = always ready)
    uint8_t filterPortBRead(uint8_t rawVal) const {
        bool e  = (port9_ & 0x20u) != 0;
        bool rw = (port9_ & 0x01u) != 0;
        bool rs = (portB_ & 0x04u) != 0;
        if (e && rw && !rs) {
            return uint8_t(rawVal & ~0x80u); // DB7 = 0 (not busy)
        }
        return rawVal;
    }

    std::string getText() const {
        std::string s(kNumChars, ' ');
        for (int i = 0; i < kNumChars; ++i) {
            uint8_t c = ddram_[kCharDdramAddr[i]];
            s[size_t(i)] = (c >= 0x20 && c < 0x7F) ? char(c) : ' ';
            if (c < 0x10) s[size_t(i)] = char(c | 0x08u); // CGRAM glyph. The 0x08-0x0F alias keeps code 0 out of C strings.
        }
        return s;
    }

    uint8_t getDdram(uint8_t addr) const { return ddram_[addr & 0x7Fu]; }
    uint8_t getCgram(uint8_t addr) const { return cgram_[addr & 0x3Fu]; }
    const std::array<uint8_t, 64>& getCgramArray() const { return cgram_; }
    bool isDisplayOn() const { return displayOn_; }
    uint64_t getWriteCount() const { return writeCount_; }

    struct State {
        uint8_t ddram[128];
        uint8_t cgram[64];
        uint8_t addr;
        uint8_t flags;
        uint8_t port9, portA, portB, prevE;
    };

    State captureState() const {
        State s{};
        std::memcpy(s.ddram, ddram_.data(), 128);
        std::memcpy(s.cgram, cgram_.data(), 64);
        s.addr = addr_;
        s.flags = uint8_t((inCgram_ ? 1 : 0) | (increment_ ? 2 : 0) | (displayOn_ ? 4 : 0) |
                          (cursorOn_ ? 8 : 0) | (blinkOn_ ? 16 : 0));
        s.port9 = port9_; s.portA = portA_; s.portB = portB_; s.prevE = prevE_ ? 1 : 0;
        return s;
    }

    void restoreState(const State& s) {
        std::memcpy(ddram_.data(), s.ddram, 128);
        std::memcpy(cgram_.data(), s.cgram, 64);
        addr_ = s.addr;
        inCgram_   = (s.flags & 1) != 0;
        increment_ = (s.flags & 2) != 0;
        displayOn_ = (s.flags & 4) != 0;
        cursorOn_  = (s.flags & 8) != 0;
        blinkOn_   = (s.flags & 16) != 0;
        port9_ = s.port9; portA_ = s.portA; portB_ = s.portB; prevE_ = (s.prevE != 0);
    }

private:
    std::array<uint8_t, 128> ddram_{};
    std::array<uint8_t, 64>  cgram_{};
    uint8_t  addr_      = 0;
    bool     inCgram_   = false;
    bool     increment_ = true;
    bool     displayOn_ = false;
    bool     cursorOn_  = false;
    bool     blinkOn_   = false;
    uint8_t  port9_     = 0;
    uint8_t  portA_     = 0;
    uint8_t  portB_     = 0;
    bool     prevE_     = false;
    uint64_t writeCount_ = 0;

    void writeCommand(uint8_t cmd) {
        ++writeCount_;
        if (cmd == 0x01) {
            ddram_.fill(' ');
            addr_ = 0;
            inCgram_ = false;
        } else if ((cmd & 0xFEu) == 0x02u) {
            addr_ = 0;
            inCgram_ = false;
        } else if ((cmd & 0xFCu) == 0x04u) {
            increment_ = (cmd & 0x02u) != 0;
        } else if ((cmd & 0xF8u) == 0x08u) {
            displayOn_ = (cmd & 0x04u) != 0;
            cursorOn_  = (cmd & 0x02u) != 0;
            blinkOn_   = (cmd & 0x01u) != 0;
        } else if ((cmd & 0xC0u) == 0x40u) {
            inCgram_ = true;
            addr_ = uint8_t(cmd & 0x3Fu);
        } else if ((cmd & 0x80u) == 0x80u) {
            inCgram_ = false;
            addr_ = uint8_t(cmd & 0x7Fu);
        }
    }

    void writeData(uint8_t data) {
        ++writeCount_;
        if (inCgram_) {
            cgram_[addr_ & 0x3Fu] = data;
            addr_ = uint8_t((addr_ + (increment_ ? 1 : -1)) & 0x3Fu);
        } else {
            ddram_[addr_ & 0x7Fu] = data;
            addr_ = uint8_t((addr_ + (increment_ ? 1 : -1)) & 0x7Fu);
        }
    }
};

} // namespace openan1x
