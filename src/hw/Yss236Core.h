/*
 * Derived from musicastudio/VOP3 (BSD-3-Clause)
 * Copyright (c) Wouter van Nifterick, Zhiyuan Wan, and James Hansen.
 * Adapted for OpenAN1x (Yamaha AN1x Dual-VOP3 Hardware Emulator).
 */
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace openan1x {

// Yamaha YSS236-F (XT013A00) "VOP3" 512-step VLIW DSP microcode execution engine.
// Runs at 24.576 MHz / 512 steps = 48,000 Hz.
class Yss236Core {
public:
    static constexpr int STEPS     = 512;
    static constexpr int SLOTS     = 128;
    static constexpr int LFOS      = 16;
    static constexpr int RAM_WORDS = 1 << 18;
    static constexpr int MCELLS    = 64;
    static constexpr int SLOTS_IO  = 16;

    // Hardware pipeline latencies & fixed-point scales (measured on Yamaha YSS236 silicon)
    static constexpr int    LAT       = 3;     // r/t write lands 3 steps later
    static constexpr int    CAPMIN    = 5;     // RAM capture window: 5..11 steps back
    static constexpr int    XFER_FROM = 3;     // steps 000..002 perform no RAM transfer
    static constexpr int    DLAT      = 3;     // m cell writes/captures land 3 steps later
    static constexpr double RANGE     = 128.0; // r/m register range [-128, 128)
    static constexpr double ACC       = 256.0; // running accumulator p wrap range [-256, 256)
    static constexpr double SAT       = 32.0;  // delay/table RAM range [-32, 32)
    static constexpr double DSAT      = 128.0; // m cell saturation
    static constexpr double LOADK     = 128.0; // class-1 constant load scale
    static constexpr double RSCALE[4] = { 1.0, 2.0, 4.0, 16.0 };

    enum { M_SERIAL, M_SERIAL2, M_LFO, M_EG, M_CAPTURE, M_CAPTURE2, M_RESULT, M_PREVIOUS };
    enum { A_P, A_R, A_M, A_NONE };

    struct Op {
        uint8_t memop;
        uint8_t dr;
        uint8_t rcopy;
        uint8_t tn;
        uint8_t tw;
        uint8_t wdata;
        uint8_t tfrac;
        uint8_t dwr;
        uint8_t idxw;
        uint8_t idxw2;   // w2[1]    signed/table index write (sine/clipper/decay)
        uint8_t idxa;    // w2[3]    add idxA to memory address
        uint8_t idxb;    // w2[4]    add idxB to memory address (pow2 octave lookup)
        uint8_t tbl;     // w2[5]    ignore ring pointer (absolute table address)
        uint8_t wrap12;  // w2[6]    mask idxA to 12 bits (& 0x0FFF) for 4096-entry exp table
        uint8_t dm;
        uint8_t msrc;
        uint8_t t;
        uint8_t m1;
        uint8_t asel;
        uint8_t m2m;
        uint8_t sub;
        uint8_t shift;
        uint8_t clamp;
        uint8_t sm;
        uint8_t sout;
        uint8_t sr;
        uint8_t mmode;
        uint8_t alu;
        uint8_t ctl;
        uint8_t gate;
        uint8_t target;
        uint8_t cmp;
        uint8_t ctlop;
        uint8_t cskip;
        uint8_t cskipAlu; // w1[15]=1, w3[3:0]=0xC: skip ALU/reg write of st+1..target-1 unless wrap/neg
    };

    // Host-written microcode, constants, tags, and table/delay slot offsets
    uint16_t prog[STEPS][5] = {};
    uint16_t coef[STEPS]    = {};
    uint8_t  tag[STEPS]     = {};
    uint16_t slot[SLOTS][2] = {};
    Op       ops[STEPS]     = {};

    // Core registers & state
    double r[128]    = {};
    double m[MCELLS] = {};
    double t[16]     = {};
    double acc       = 0.0;
    double x         = 0.0, px = 0.0;
    bool   hasx      = true, haspx = false;
    double src       = 0.0, psrc = 0.0;
    double wlatch    = 0.0;
    bool   haswl     = false;
    double idx       = 0.0;
    double idxB      = 0.0;

    std::vector<double> ram;
    int32_t ptr = 0;
    int64_t n   = 0;

    // External I/O slots for the current sample pass
    double in[4][SLOTS_IO] = {};
    double out[SLOTS_IO]   = {};
    double lfo[LFOS]       = {};

    // Configurable table-index scale (default 256.0 = 1:1 with y * 256; tunable during bring-up if needed)
    double idxScale = 256.0;

    // Diagnostics
    uint64_t passCount = 0;
    uint32_t maxTableAddr = 0;

    Yss236Core() : ram(RAM_WORDS, 0.0) {
        decodeAll();
        reset();
    }

    static void decodeOp(const uint16_t* w, Op& o) {
        o.memop  = uint8_t(w[0] & 7);
        o.dr     = uint8_t(w[1] & 0x7f);
        o.rcopy  = uint8_t((w[1] >> 7) & 1);
        o.tn     = uint8_t((w[1] >> 8) & 15);
        o.tw     = uint8_t((w[1] >> 12) & 1); // 1: write ALU/frac to t[tn]; 0 (with tn!=0): write s16(coef) to t[tn]
        o.ctl    = uint8_t((w[1] >> 15) & 1);
        o.gate   = uint8_t(o.ctl && (w[3] & 15) == 8);
        o.target = uint8_t(w[4] >> 8);
        o.cmp    = uint8_t(w[2] & 1);
        {
            int code = (w[3] >> 4) & 7;
            o.cskip = uint8_t(o.ctl && (w[3] & 15) == 0xD && (code == 6 || code == 4 || code == 1) ? code : 0);
            o.cskipAlu = uint8_t(o.ctl && (w[3] & 15) == 0xC ? 1 : 0);
        }
        o.ctlop  = uint8_t(o.gate || o.cskip || o.cskipAlu);
        o.wdata  = uint8_t((w[1] >> 13) & 1);
        o.tfrac  = uint8_t((w[1] >> 14) & 1);
        o.dwr    = uint8_t((w[1] >> 8) & 0x1f);

        o.idxw2  = uint8_t((w[2] >> 1) & 1);
        o.idxw   = uint8_t((w[2] >> 2) & 1);
        o.idxa   = uint8_t((w[2] >> 3) & 1);
        o.idxb   = uint8_t((w[2] >> 4) & 1);
        o.tbl    = uint8_t((w[2] >> 5) & 1);
        o.wrap12 = uint8_t((w[2] >> 6) & 1);
        o.dm     = uint8_t((w[2] >> 7) & 0x3f);
        o.msrc   = uint8_t((w[2] >> 13) & 7);

        o.t      = uint8_t(w[3] & 7);
        o.m1     = uint8_t((w[3] >> 3) & 3);
        o.asel   = uint8_t((w[3] >> 6) & 3);
        o.m2m    = uint8_t((w[3] >> 8) & 1);
        o.sub    = uint8_t((w[3] >> 10) & 1);
        o.shift  = uint8_t((w[3] >> 12) & 3);
        o.clamp  = uint8_t((w[3] >> 14) & 3);

        o.sm     = uint8_t(w[4] & 0x3f);
        o.sout   = uint8_t((w[4] >> 6) & 1);
        o.sr     = uint8_t((w[4] >> 7) & 0x7f);
        o.mmode  = uint8_t((w[4] >> 14) & 3);
        o.alu    = uint8_t(o.mmode || o.asel || o.shift || o.clamp || o.sub);
    }

    void decode(int st) { decodeOp(prog[st], ops[st]); }
    void decodeAll() {
        for (int st = 0; st < STEPS; ++st) decode(st);
    }

    void reset(bool keepRam = false) {
        std::fill(std::begin(r), std::end(r), 0.0);
        std::fill(std::begin(m), std::end(m), 0.0);
        std::fill(std::begin(t), std::end(t), 0.0);
        if (!keepRam) std::fill(ram.begin(), ram.end(), 0.0);

        acc = x = px = src = psrc = wlatch = idx = idxB = 0.0;
        hasx = true;
        haspx = haswl = false;
        ptr = 0;
        n = 0;
        m_skip = 0;
        m_skipAlu = 0;
        m_flag = 0;
        m_ovf = false;
        for (auto& q : m_rq) q.reg = -1;
        for (auto& q : m_dq) q.reg = -1;
        for (auto& q : m_tq) q.reg = -1;
        m_iqn = 0;
        m_iqBn = 0;
        m_nhist = 0;
        std::memset(in, 0, sizeof(in));
        std::memset(out, 0, sizeof(out));
        std::memset(lfo, 0, sizeof(lfo));
        passCount = 0;
    }

    uint32_t slotOffset(int s) const {
        return (uint32_t(slot[s & 0x7f][0] & 0x1ff) << 9) | (slot[s & 0x7f][1] & 0x1ff);
    }

    void pass() {
        m_skip = 0;
        m_skipAlu = 0;
        for (int st = 0; st < STEPS; ++st) {
            step(st);
        }
        m_nhist = 0;
        ptr = (ptr - 1) & (RAM_WORDS - 1);
        ++passCount;
    }

    void trigger() {
        for (int st = 0; st < STEPS; ++st) {
            if (ops[st].gate) {
                for (int g = st + 1; g < STEPS && !ops[g].ctl; ++g) {
                    if (ops[g].mmode == 1 && ops[g].dr) {
                        r[ops[g].dr] = mode(LOADK * s16(coef[g]) * RSCALE[ops[g].shift], ops[g].clamp);
                    }
                }
            }
        }
    }

    static double dac(double v) {
        return std::floor(std::clamp(v / 4.0, -8.0, 8.0) * 16384.0) / 16384.0;
    }

    struct Pend { int32_t reg = -1; double v = 0.0; };
    struct Xfer { int32_t st = 0;   double v = 0.0; };

    Pend    m_rq[4] = {};
    Pend    m_dq[4] = {};
    Pend    m_tq[4] = {};
    Xfer    m_hist[STEPS] = {};
    int32_t m_nhist = 0;
    int32_t m_skip    = 0;
    int32_t m_skipAlu = 0;
    int32_t m_flag    = 0;
    bool    m_ovf     = false;
    int32_t m_iqn   = 0;
    int64_t m_iq_at[4] = {};
    double  m_iq_v[4]  = {};
    int32_t m_iqBn  = 0;
    int64_t m_iqB_at[4] = {};
    double  m_iqB_v[4]  = {};

private:
    static inline double s16(uint16_t k) { return double(int16_t(k)) * (1.0 / 32768.0); }

    static inline double pymod(double a, double mod) {
        double v = std::fmod(a, mod);
        if (v != 0.0 && ((mod < 0.0) != (v < 0.0))) v += mod;
        return v;
    }

    static inline double clip2(double v, double lo, double hi) {
        double m = v < hi ? v : hi;
        return lo < m ? m : lo;
    }

    static inline double clip(double v, double c) { return clip2(v, -c, c); }

    static inline double mode(double y, int mo) {
        if (mo == 0) {
            double a = y + RANGE;
            if (a >= 0.0 && a < 2.0 * RANGE) return a - RANGE;
            return pymod(a, 2.0 * RANGE) - RANGE;
        }
        y = clip2(y, -RANGE, RANGE - 1.0 / 256.0);
        return mo == 2 ? (0.0 < y ? y : 0.0) : (mo == 3 ? std::fabs(y) : y);
    }

    static inline double accmode(double y, int mo) {
        if (mo != 0) return mode(y, mo);
        double a = y + ACC;
        if (a >= 0.0 && a < 2.0 * ACC) return a - ACC;
        return pymod(a, 2.0 * ACC) - ACC;
    }

    inline uint32_t addr(int s, int older, bool tbl) const {
        if (tbl) {
            uint32_t a = uint32_t(int32_t(slotOffset(s)) + older) & (RAM_WORDS - 1);
            return a;
        }
        return uint32_t(ptr + int32_t(slotOffset(s)) + older) & (RAM_WORDS - 1);
    }

    inline double captured(double old, int st) const {
        for (int i = m_nhist; i-- > 0;) {
            if (m_hist[i].st <= st - 12) break;
            if (m_hist[i].st <= st - CAPMIN) return m_hist[i].v;
        }
        return old;
    }

    inline void pushHist(int st, double v) {
        if (m_nhist < STEPS) m_hist[m_nhist++] = { st, v };
    }

    inline void queueR(int reg, double v) { m_rq[(n + LAT) & 3]  = { reg, v }; }
    inline void queueD(int cel, double v) { m_dq[(n + DLAT) & 3] = { cel, v }; }
    inline void queueT(int reg, double v) { m_tq[(n + LAT) & 3]  = { reg, v }; }

    inline int curIdx() {
        if (m_iqn) {
            int k = 0;
            while (k < m_iqn && m_iq_at[k] <= n) idx = m_iq_v[k++];
            for (int j = k; j < m_iqn; ++j) {
                m_iq_at[j - k] = m_iq_at[j];
                m_iq_v[j - k]  = m_iq_v[j];
            }
            m_iqn -= k;
        }
        return int(idx);
    }

    inline void queueI(double v) {
        curIdx();
        if (m_iqn < 4) {
            m_iq_at[m_iqn] = n + LAT;
            m_iq_v[m_iqn++] = v;
        }
    }

    inline int curIdxB() {
        if (m_iqBn) {
            int k = 0;
            while (k < m_iqBn && m_iqB_at[k] <= n) idxB = m_iqB_v[k++];
            for (int j = k; j < m_iqBn; ++j) {
                m_iqB_at[j - k] = m_iqB_at[j];
                m_iqB_v[j - k]  = m_iqB_v[j];
            }
            m_iqBn -= k;
        }
        return int(idxB);
    }

    inline void queueIB(double v) {
        curIdxB();
        if (m_iqBn < 4) {
            m_iqB_at[m_iqBn] = n + LAT;
            m_iqB_v[m_iqBn++] = v;
        }
    }

    inline void tWrite(const Op& o, int st, double y) {
        if (o.tw) {
            double w = (o.tfrac && o.idxw2) ? (y * 16.0) : (y * 256.0);
            double v = o.tfrac ? (w - std::floor(w))
                               : clip2(w, -32768.0, 32767.0) * (1.0 / 32768.0);
            queueT(o.tn, v);
        } else if (o.tn) {
            queueT(o.tn, s16(coef[st]));
        }
    }

    inline double adder(const Op& o) const {
        switch (o.asel) {
            case A_P: return acc;
            case A_R: return o.sr ? x : acc * (1.0 / 32768.0);
            case A_M: return o.sm ? src : acc * (1.0 / 32768.0);
            default:  return 0.0;
        }
    }

    inline void aluOnly(const Op& o) {
        psrc = src;
        src = m[o.sm];
        double y = o.sub ? -adder(o) : adder(o);
        y *= RSCALE[o.shift];
        if (o.dr && !o.rcopy) queueR(o.dr, mode(y, o.clamp));
        acc = accmode(y, o.clamp);
        if (o.cmp) m_flag = (acc > 0.0) - (acc < 0.0);
    }

    inline void step(int st) {
        ++n;
        // Commit pipeline writes issued LAT steps ago
        {
            Pend& q = m_rq[n & 3];
            if (q.reg > 0) r[q.reg] = q.v;
            q.reg = -1;
            Pend& d = m_dq[n & 3];
            if (d.reg >= 0) m[d.reg] = d.v;
            d.reg = -1;
            Pend& tq = m_tq[n & 3];
            if (tq.reg >= 0) t[tq.reg] = tq.v;
            tq.reg = -1;
        }

        const Op& o = ops[st];
        if (st < m_skip) return;

        if (o.ctlop) {
            if (o.tn && !o.tw) queueT(o.tn, s16(coef[st]));
            if (o.cskipAlu) {
                // AN1x hard-sync conditional skip (w3 = 0x008C): run ALU/writes of next step only on wrap/neg
                bool run = m_ovf || (m_flag < 0);
                if (!run) m_skipAlu = (st & 0x100) | o.target;
                return;
            }
            bool run = !o.gate && (o.cskip == 6 ? m_flag > 0 : (o.cskip == 4 && m_flag < 0));
            if (!run) m_skip = (st & 0x100) | o.target;
            return;
        }

        const int cls   = o.mmode;
        const int route = o.shift;
        const int mo    = o.clamp;
        const int page  = (st >> 5) & 15;
        const int s     = st >> 2;
        const bool xferPhase = (st >= XFER_FROM);

        // Delay/Table RAM read
        if (xferPhase && (o.memop == 2 || o.memop == 3 || o.memop == 4 || o.memop == 6)) {
            int older = (o.memop & 4) ? 1 : 0;
            int idxOff = 0;
            if (o.idxa) {
                int ia = curIdx();
                idxOff = o.wrap12 ? (ia & 0x0FFF) : ia;
            } else if (o.idxb) {
                idxOff = curIdxB();
            }
            uint32_t a = addr(s, older + idxOff, o.tbl != 0);
            if (a > maxTableAddr && a < 0x10000) maxTableAddr = a;
            pushHist(st, ram[a]);
        }

        // m cell moves from hardware sources
        if (o.dm) {
            int c = o.dm;
            switch (o.msrc) {
                case M_SERIAL:
                case M_SERIAL2:
                case M_EG:
                    queueD(c, in[o.msrc][page]);
                    break;
                case M_LFO:
                    // On YSS236 AN1x silicon, M_LFO reads LFO channel ((page - 1) & 15)
                    queueD(c, lfo[(page - 1) & 15]);
                    break;
                case M_CAPTURE:
                case M_CAPTURE2:
                    queueD(c, captured(m[c], st));
                    break;
                default:
                    break;
            }
        }

        if (o.sout) out[page] = m[o.sm];

        if (st < m_skipAlu) return; // Memory read & m-capture ran, skip ALU & register writes

        if (cls != 2 && cls != 3) {
            px = x; haspx = hasx; hasx = (o.sr != 0);
            x = o.sr ? r[o.sr] : 0.0;
        }

        if (cls == 1) {
            psrc = src; src = m[o.sm];
            double a = adder(o);
            double v = LOADK * s16(coef[st]) + (o.sub ? -a : a);
            v *= RSCALE[route];
            if (o.dr) queueR(o.dr, mode(v, mo));
            acc = accmode(v, mo);
            if (o.cmp) m_flag = (acc > 0.0) - (acc < 0.0);
            if (o.msrc == M_RESULT && o.dm && (o.dwr || !o.dr)) {
                queueD(o.dm, clip(acc, DSAT));
            }
            tWrite(o, st, acc);
            if (o.idxw) {
                if (o.wdata) queueIB(std::floor(acc * idxScale));
                else         queueI(std::floor(acc * idxScale));
            } else if (o.idxw2) {
                queueI(std::floor(mode(acc, mo) * 16.0));
            }
            if (o.wdata && !o.idxw) {
                if (xferPhase && o.memop == 1) {
                    haswl = false;
                } else {
                    wlatch = clip(acc, SAT);
                    haswl = true;
                }
            }
            if (xferPhase && o.memop == 1) {
                double outv = clip(acc, SAT);
                if (haswl) { outv = wlatch; haswl = false; }
                ram[addr(s, o.idxa ? curIdx() : 0, o.tbl != 0)] = outv;
            }
            return;
        }

        if (cls == 0) {
            if (xferPhase && o.memop == 1 && haswl) {
                ram[addr(s, o.idxa ? curIdx() : 0, o.tbl != 0)] = wlatch;
                haswl = false;
            }
            if (o.alu) aluOnly(o);
            return;
        }

        // Classes 2 and 3
        double k = s16(coef[st]);
        bool rden = (o.m1 >= 2);
        double g = (cls == 3) ? 1.0 : (rden ? t[((o.m1 & 1) << 3) | o.t] : k);
        double xv = o.sr ? r[o.sr] : 0.0;
        px = x; haspx = hasx; x = xv; hasx = (o.sr != 0);
        psrc = src; src = m[o.sm];
        double m2 = o.m2m ? src : xv;
        double prod = (cls == 3) ? m2 : (g * m2);
        double a = adder(o);
        double yRaw = (o.sub ? (prod - a) : (prod + a)) * RSCALE[route];
        double y = yRaw;

        if (o.dr && o.rcopy) {
            queueR(o.dr, haspx ? px : xv);
        } else if (o.dr) {
            queueR(o.dr, mode(y, mo));
        }

        double yMod = mode(y, mo);
        y = acc = accmode(y, mo);
        if (o.cmp) {
            m_flag = (y > 0.0) - (y < 0.0);
            m_ovf = (mo == 0) && (yRaw >= RANGE || yRaw < -RANGE);
        }
        double outv = clip(y, SAT);

        if (o.dm) {
            int c = o.dm;
            if (o.msrc == M_PREVIOUS) {
                queueD(c, psrc);
            } else if (o.msrc == M_RESULT && (!(o.m2m && o.asel == A_NONE) || o.dm != o.sm)) {
                queueD(c, clip(y, DSAT));
            }
        }

        tWrite(o, st, y);
        if (o.idxw) {
            if (o.wdata) queueIB(std::floor(y * idxScale));
            else         queueI(std::floor(y * idxScale));
        } else if (o.idxw2) {
            queueI(std::floor(yMod * 16.0));
        }

        if (o.wdata && !o.idxw) {
            if (xferPhase && o.memop == 1) {
                haswl = false;
            } else {
                wlatch = outv;
                haswl = true;
            }
        }
        if (xferPhase && o.memop == 1) {
            if (haswl) {
                outv = wlatch;
                haswl = false;
            }
            ram[addr(s, o.idxa ? curIdx() : 0, o.tbl != 0)] = outv;
        }
    }
};

} // namespace openan1x
