/*
 * Derived from musicastudio/VOP3 (BSD-3-Clause)
 * Copyright (c) Wouter van Nifterick, Zhiyuan Wan, and James Hansen.
 * Adapted for OpenAN1x (AN1x Dual-VOP3 Hardware Emulator).
 */
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace openan1x {

// YSS236-F (XT013A00) "VOP3" 512-step VLIW DSP microcode execution engine.
// Runs at 24.576 MHz / 512 steps = 48,000 Hz.
class Yss236Core {
public:
    static constexpr int STEPS     = 512;
    static constexpr int SLOTS     = 128;
    static constexpr int LFOS      = 16;
    static constexpr int RAM_WORDS = 1 << 18;
    static constexpr int MCELLS    = 64;
    static constexpr int SLOTS_IO  = 16;

    // Hardware pipeline latencies & fixed-point scales (measured on YSS236 silicon)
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

    static constexpr int kROff     = 0;
    static constexpr int kRSink    = 128;
    static constexpr int kMOff     = 129;
    static constexpr int kMSink    = 129 + MCELLS;
    static constexpr int kTOff     = kMSink + 1;
    static constexpr int kTSink    = kTOff + 16;
    static constexpr int kAccOff   = kTSink + 1;
    static constexpr int kZeroOff  = kAccOff + 1;
    static constexpr int kOneOff   = kZeroOff + 1;
    static constexpr int kLoadKOff = kOneOff + 1;
    static constexpr int kCoefOff     = kLoadKOff + 1;
    static constexpr int kIoOff       = kCoefOff + STEPS;   // in[4][16] (64) + lfo[16] (16) = 80
    static constexpr int kLfoOff      = kIoOff + 64;
    static constexpr int kClipAccOff  = kLfoOff + LFOS;
    static constexpr int kBankSize    = kClipAccOff + 2;

    enum : uint16_t {
        F_CTL       = 1u << 0,
        F_MEM_READ  = 1u << 1,
        F_MEM_WRITE = 1u << 2,
        F_CAPTURE   = 1u << 3,
        F_DM_PREV   = 1u << 4,
        F_SOUT      = 1u << 5,
        F_RCOPY     = 1u << 6,
        F_TW_ALU    = 1u << 7,
        F_IDX       = 1u << 8,
        F_WDATA     = 1u << 9,
        F_CLS0      = 1u << 10,
        F_CLAMP3    = 1u << 11,
        F_DM_PRE_IO = 1u << 12,
        F_DM_POST_R = 1u << 13,
    };

    static constexpr uint16_t F_SUPER_SLOW = F_MEM_WRITE | F_WDATA | F_CLS0 | F_CLAMP3 | F_DM_PREV;
    static constexpr double kAScale[5] = { 0.0, 1.0, -1.0, 1.0 / 32768.0, -1.0 / 32768.0 };
    static constexpr double kClipLo[2] = { -RANGE, 0.0 };
    static constexpr double kClipHi[2] = { RANGE, RANGE - 1.0 / 256.0 };

    struct alignas(16) FastOp {
        uint16_t gOff     = kZeroOff;
        uint16_t m2Off    = kZeroOff;
        uint16_t aOff     = kZeroOff;
        uint16_t dmSrcOff = kZeroOff;
        uint16_t flags    = F_CLS0;
        uint8_t  dmSink   = uint8_t(kMSink);
        uint8_t  tSink    = uint8_t(kTSink);
        uint8_t  drSink   = uint8_t(kRSink);
        uint8_t  sr       = 0;
        uint8_t  smShift  = 0; // [5:0]=sm, [7:6]=shift
        uint8_t  pack     = 0; // [2:0]=aScaleIdx, [4:3]=clamp, [5]=cmp, [6]=isCls23
    };
    static_assert(sizeof(FastOp) == 16, "FastOp must be 16 bytes");

    struct BankPend { uint16_t reg = kRSink; double v = 0.0; };

    // Host-written microcode, constants, tags, and table/delay slot offsets
    uint16_t prog[STEPS][5]  = {};
    uint16_t coef[STEPS]     = {};
    uint8_t  tag[STEPS]      = {};
    uint16_t slot[SLOTS][2]  = {};
    Op       ops[STEPS]      = {};
    FastOp   fastOps[STEPS]  = {};
    uint32_t slotOff_[SLOTS] = {};
    alignas(64) double bank_[kBankSize] = {};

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
    uint32_t noise_ = 1;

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

    inline void setCoef(int st, uint16_t v) {
        coef[st] = v;
        bank_[kCoefOff + st] = s16(v);
    }

    inline void setSlot(int s, int which, uint16_t v) {
        slot[s][which] = v;
        slotOff_[s] = (uint32_t(slot[s][0] & 0x1ff) << 9) | (slot[s][1] & 0x1ff);
    }

    void decode(int st) {
        Op& o = ops[st];
        decodeOp(prog[st], o);
        FastOp& fo = fastOps[st];
        const bool xferPhase = (st >= XFER_FROM);
        const bool isMemRead = xferPhase && (o.memop == 2 || o.memop == 3 || o.memop == 4 || o.memop == 6);
        const bool isMemWrite = xferPhase && (o.memop == 1);
        const int page = (st >> 5) & 15;
        uint16_t fl = 0;
        if (o.ctlop) fl |= F_CTL;
        if (isMemRead) fl |= F_MEM_READ;
        if (isMemWrite) fl |= F_MEM_WRITE;
        if (o.sout) fl |= F_SOUT;
        if (o.dr && o.rcopy && o.mmode >= 2) fl |= F_RCOPY;
        if (o.tw) fl |= F_TW_ALU;
        if (o.idxw || o.idxw2) fl |= F_IDX;
        if (o.wdata && !o.idxw) fl |= F_WDATA;
        if (o.mmode == 0) fl |= F_CLS0;
        if (o.clamp == 3) fl |= F_CLAMP3;

        fo.dmSink = kMSink;
        fo.dmSrcOff = kZeroOff;
        if (o.dm != 0) {
            switch (o.msrc) {
                case M_SERIAL:
                case M_SERIAL2:
                case M_EG:
                    fo.dmSink = uint16_t(kMOff + o.dm);
                    fo.dmSrcOff = uint16_t(kIoOff + o.msrc * SLOTS_IO + page);
                    fl |= F_DM_PRE_IO;
                    break;
                case M_LFO:
                    fo.dmSink = uint16_t(kMOff + o.dm);
                    fo.dmSrcOff = uint16_t(kLfoOff + ((page - 1) & 15));
                    fl |= F_DM_PRE_IO;
                    break;
                case M_CAPTURE:
                case M_CAPTURE2:
                    fl |= F_CAPTURE;
                    break;
                case M_PREVIOUS:
                    if (o.mmode >= 2) fl |= F_DM_PREV;
                    break;
                case M_RESULT: {
                    bool en = false;
                    if (o.mmode == 1) en = (o.dwr || !o.dr);
                    else if (o.mmode >= 2) en = (!(o.m2m && o.asel == A_NONE) || o.dm != o.sm);
                    if (en) {
                        fo.dmSink = uint16_t(kMOff + o.dm);
                        fo.dmSrcOff = kClipAccOff;
                        fl |= F_DM_POST_R;
                    }
                    break;
                }
                default: break;
            }
        }
        fo.tSink = (!o.tw && o.tn) ? uint8_t(kTOff + o.tn) : uint8_t(kTSink);
        fo.sr = o.sr;
        fo.smShift = uint8_t((o.sm & 0x3Fu) | ((o.shift & 3u) << 6));
        fo.drSink = o.dr ? o.dr : uint8_t(kRSink);
        const uint8_t isCls23 = (o.mmode >= 2) ? 1u : 0u;
        uint8_t aScaleIdx = 0;
        if (o.mmode == 1) {
            fo.gOff = uint16_t(kCoefOff + st);
            fo.m2Off = kLoadKOff;
        } else {
            if (o.mmode == 3) {
                fo.gOff = kOneOff;
            } else if (o.m1 >= 2) {
                fo.gOff = uint16_t(kTOff + (((o.m1 & 1) << 3) | o.t));
            } else {
                fo.gOff = uint16_t(kCoefOff + st);
            }
            fo.m2Off = o.m2m ? uint16_t(kMOff + o.sm) : uint16_t(kROff + o.sr);
        }
        switch (o.asel) {
            case A_P: fo.aOff = kAccOff; aScaleIdx = o.sub ? 2u : 1u; break;
            case A_R:
                if (o.sr) { fo.aOff = uint16_t(kROff + o.sr); aScaleIdx = o.sub ? 2u : 1u; }
                else      { fo.aOff = kAccOff; aScaleIdx = o.sub ? 4u : 3u; }
                break;
            case A_M:
                if (o.sm) { fo.aOff = uint16_t(kMOff + o.sm); aScaleIdx = o.sub ? 2u : 1u; }
                else      { fo.aOff = kAccOff; aScaleIdx = o.sub ? 4u : 3u; }
                break;
            default:  fo.aOff = kZeroOff; aScaleIdx = 0u; break;
        }
        fo.flags = fl;
        fo.pack = uint8_t(aScaleIdx | ((o.clamp & 3u) << 3) | ((o.cmp & 1u) << 5) | (isCls23 << 6));
    }
    void decodeAll() {
        for (int st = 0; st < STEPS; ++st) decode(st);
    }

    void reset(bool keepRam = false) {
        std::fill(std::begin(r), std::end(r), 0.0);
        std::fill(std::begin(m), std::end(m), 0.0);
        std::fill(std::begin(t), std::end(t), 0.0);
        std::fill(std::begin(bank_), std::end(bank_), 0.0);
        bank_[kZeroOff]  = 0.0;
        bank_[kOneOff]   = 1.0;
        bank_[kLoadKOff] = LOADK;
        for (int st = 0; st < STEPS; ++st) bank_[kCoefOff + st] = s16(coef[st]);
        for (int s = 0; s < SLOTS; ++s) slotOff_[s] = (uint32_t(slot[s][0] & 0x1ff) << 9) | (slot[s][1] & 0x1ff);
        if (!keepRam) std::fill(ram.begin(), ram.end(), 0.0);

        acc = x = px = src = psrc = wlatch = idx = idxB = 0.0;
        hasx = true;
        haspx = haswl = false;
        ptr = 0;
        n = 0;
        noise_ = 1;
        m_skip = 0;
        m_skipAlu = 0;
        m_flag = 0;
        m_ovf = false;
        for (auto& q : m_rq) q.reg = -1;
        for (auto& q : m_dq) q.reg = -1;
        for (auto& q : m_tq) q.reg = -1;
        for (int i = 0; i < 4; ++i) {
            m_rqB[i] = { kRSink, 0.0 };
            m_dqB[i] = { kMSink, 0.0 };
            m_tqB[i] = { kTSink, 0.0 };
        }
        m_iqn = 0;
        m_iqBn = 0;
        m_nhist = 0;
        std::memset(in, 0, sizeof(in));
        std::memset(out, 0, sizeof(out));
        std::memset(lfo, 0, sizeof(lfo));
        passCount = 0;
    }

    uint32_t slotOffset(int s) const {
        return slotOff_[s & 0x7f];
    }

    void pass() {
        m_skip = 0;
        m_skipAlu = 0;
        double* const __restrict bk = bank_;
        const FastOp* const __restrict fops = fastOps;
        const Op* const __restrict opArr = ops;
        const double* const __restrict ramPtr = ram.data();
        std::memcpy(bk + kIoOff, in, sizeof(in));
        std::memcpy(bk + kLfoOff, lfo, sizeof(lfo));
        BankPend rq[4] = { m_rqB[0], m_rqB[1], m_rqB[2], m_rqB[3] };
        BankPend dq[4] = { m_dqB[0], m_dqB[1], m_dqB[2], m_dqB[3] };
        BankPend tq[4] = { m_tqB[0], m_tqB[1], m_tqB[2], m_tqB[3] };
        int64_t ln = n;
        double lx = x, lpx = px, lsrc = src, lpsrc = psrc;
        bool lhasx = hasx, lhaspx = haspx;
        int32_t lnhist = 0;
        int32_t lskip = 0, lskipAlu = 0;
        const int32_t lptr = ptr;

        for (int st = 0; st < STEPS; ++st) {
            const uint32_t cSlot = uint32_t(++ln) & 3u;
            bk[rq[cSlot].reg] = rq[cSlot].v; rq[cSlot].reg = kRSink;
            bk[dq[cSlot].reg] = dq[cSlot].v; dq[cSlot].reg = kMSink;
            bk[tq[cSlot].reg] = tq[cSlot].v; tq[cSlot].reg = kTSink;
            if (st < lskip) continue;

            const FastOp& fo = fops[st];
            const uint16_t fl = fo.flags;
            if ((fl & F_CTL) != 0) {
                const uint32_t qSlot = (cSlot + LAT) & 3u;
                tq[qSlot] = { fo.tSink, bk[kCoefOff + st] };
                const Op& o = opArr[st];
                if (o.cskipAlu) {
                    if (!(m_ovf || (m_flag < 0))) lskipAlu = (st & 0x100) | o.target;
                } else {
                    const bool run = !o.gate && (o.cskip == 6 ? m_flag > 0 : (o.cskip == 4 && m_flag < 0));
                    if (!run) lskip = (st & 0x100) | o.target;
                }
                continue;
            }
            if ((fl & F_SUPER_SLOW) == 0 && st >= lskipAlu) {
                const uint32_t qSlot = (cSlot + LAT) & 3u;
                if (fl & (F_MEM_READ | F_CAPTURE | F_SOUT)) {
                    if (fl & F_MEM_READ) {
                        const Op& o = opArr[st];
                        int idxOff = (o.memop & 4) ? 1 : 0;
                        if (o.idxa) {
                            n = ln;
                            int ia = curIdx();
                            idxOff += o.wrap12 ? (ia & 0x0FFF) : ia;
                        } else if (o.idxb) {
                            n = ln;
                            idxOff += curIdxB();
                        }
                        uint32_t base = slotOff_[st >> 2] + uint32_t(idxOff);
                        if (!o.tbl) base += uint32_t(lptr);
                        m_hist[lnhist++] = { st, ramPtr[base & (RAM_WORDS - 1)] };
                    }
                    if (fl & F_CAPTURE) {
                        const uint16_t dst = uint16_t(kMOff + opArr[st].dm);
                        double cv = bk[dst];
                        for (int i = lnhist; i-- > 0;) {
                            const int hst = m_hist[i].st;
                            if (hst <= st - 12) break;
                            if (hst <= st - CAPMIN) { cv = m_hist[i].v; break; }
                        }
                        if (opArr[st].msrc == M_CAPTURE2) cv = noiseWord();
                        dq[qSlot] = { dst, cv };
                    }
                    if (fl & F_SOUT) {
                        out[(st >> 5) & 15] = bk[kMOff + (fo.smShift & 0x3Fu)];
                    }
                }

                const uint8_t sm = fo.smShift & 0x3Fu;
                const uint8_t pk = fo.pack;
                const double xv = bk[fo.sr];
                lpx = lx; lhaspx = lhasx; lx = xv; lhasx = (fo.sr != 0);
                lpsrc = lsrc; lsrc = bk[kMOff + sm];

                const double yRaw = (bk[fo.gOff] * bk[fo.m2Off] + bk[fo.aOff] * kAScale[pk & 7u]) * RSCALE[fo.smShift >> 6];
                const uint8_t cl = (pk >> 3) & 3u;
                double ym = yRaw < kClipHi[cl != 0] ? yRaw : kClipHi[cl != 0];
                const double cLo = kClipLo[cl == 2u];
                ym = ym > cLo ? ym : cLo;
                double yAcc = ym;
#if defined(__clang__) || defined(__GNUC__)
                if (__builtin_expect(yRaw < -RANGE || yRaw >= RANGE, 0)) {
#else
                if (yRaw < -RANGE || yRaw >= RANGE) {
#endif
                    if (cl == 0u) {
                        const double ar = yRaw + RANGE;
                        ym = ar - (2.0 * RANGE) * fastFloor(ar * (1.0 / (2.0 * RANGE))) - RANGE;
                        const double aa = yRaw + ACC;
                        yAcc = (aa >= 0.0 && aa < 2.0 * ACC)
                            ? yRaw : (aa - (2.0 * ACC) * fastFloor(aa * (1.0 / (2.0 * ACC))) - ACC);
                    }
                }
                rq[qSlot] = { fo.drSink, (fl & F_RCOPY) ? (lhaspx ? lpx : xv) : ym };
                bk[kAccOff] = yAcc;
                tq[qSlot] = { fo.tSink, bk[kCoefOff + st] };

                if (fl & (F_DM_PRE_IO | F_DM_POST_R | F_TW_ALU | F_IDX)) {
                    if (fl & (F_DM_PRE_IO | F_DM_POST_R)) {
                        if (fl & F_DM_POST_R) bk[kClipAccOff] = clip(yAcc, DSAT);
                        dq[qSlot] = { fo.dmSink, bk[fo.dmSrcOff] };
                    }
                    if (fl & F_TW_ALU) {
                        const Op& o = opArr[st];
                        const double w = (o.tfrac && o.idxw2) ? (yAcc * 16.0) : (yAcc * 256.0);
                        const double tv = o.tfrac ? (w - fastFloor(w))
                                                  : clip2(w, -32768.0, 32767.0) * (1.0 / 32768.0);
                        tq[qSlot] = { uint16_t(kTOff + o.tn), tv };
                    }
                    if (fl & F_IDX) {
                        n = ln;
                        const Op& o = opArr[st];
                        if (o.idxw) {
                            if (o.wdata) queueIB(fastFloor(yAcc * idxScale));
                            else         queueI(fastFloor(yAcc * idxScale));
                        } else {
                            queueI(fastFloor(ym * 16.0));
                        }
                    }
                }
                if (pk & 0x20u) {
                    m_flag = (yAcc > 0.0) - (yAcc < 0.0);
                    if (pk & 0x40u) m_ovf = (cl == 0u) && (yRaw >= RANGE || yRaw < -RANGE);
                }
                continue;
            }
            for (int i = 0; i < 4; ++i) { m_rqB[i] = rq[i]; m_dqB[i] = dq[i]; m_tqB[i] = tq[i]; }
            n = ln; x = lx; px = lpx; src = lsrc; psrc = lpsrc; hasx = lhasx; haspx = lhaspx; m_nhist = lnhist;
            m_skip = lskip; m_skipAlu = lskipAlu;
            stepSlow(st);
            for (int i = 0; i < 4; ++i) { rq[i] = m_rqB[i]; dq[i] = m_dqB[i]; tq[i] = m_tqB[i]; }
            lx = x; lpx = px; lsrc = src; lpsrc = psrc; lhasx = hasx; lhaspx = haspx; lnhist = m_nhist;
            lskip = m_skip; lskipAlu = m_skipAlu;
        }
        for (int i = 0; i < 4; ++i) { m_rqB[i] = rq[i]; m_dqB[i] = dq[i]; m_tqB[i] = tq[i]; }
        m_skip = lskip; m_skipAlu = lskipAlu;
        n = ln; x = lx; px = lpx; src = lsrc; psrc = lpsrc; hasx = lhasx; haspx = lhaspx;
        acc = bk[kAccOff];
        m_nhist = 0;
        ptr = (ptr - 1) & (RAM_WORDS - 1);
        ++passCount;
    }

    void trigger() {
        for (int st = 0; st < STEPS; ++st) {
            if (ops[st].gate) {
                for (int g = st + 1; g < STEPS && !ops[g].ctl; ++g) {
                    if (ops[g].mmode == 1 && ops[g].dr) {
                        double v = mode(LOADK * bank_[kCoefOff + g] * RSCALE[ops[g].shift], ops[g].clamp);
                        bank_[kROff + ops[g].dr] = v;
                        r[ops[g].dr] = v;
                    }
                }
            }
        }
    }

    static double dac(double v) {
        return fastFloor(std::clamp(v / 4.0, -8.0, 8.0) * 16384.0) / 16384.0;
    }

    struct Pend { int32_t reg = -1; double v = 0.0; };
    struct Xfer { int32_t st = 0;   double v = 0.0; };

    Pend    m_rq[4] = {};
    Pend    m_dq[4] = {};
    Pend    m_tq[4] = {};
    BankPend m_rqB[4] = {};
    BankPend m_dqB[4] = {};
    BankPend m_tqB[4] = {};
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
    static inline double fastFloor(double v) { if (std::fabs(v) < 4503599627370496.0) { double t = double(int64_t(v)); return t > v ? t - 1.0 : t; } return v; }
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
            if (a >= 0.0 && a < 2.0 * RANGE) return y;
            return a - (2.0 * RANGE) * fastFloor(a * (1.0 / (2.0 * RANGE))) - RANGE;
        }
        y = clip2(y, -RANGE, RANGE - 1.0 / 256.0);
        return mo == 2 ? (0.0 < y ? y : 0.0) : (mo == 3 ? std::fabs(y) : y);
    }

    static inline double accmode(double y, int mo) {
        if (mo != 0) return mode(y, mo);
        double a = y + ACC;
        if (a >= 0.0 && a < 2.0 * ACC) return y;
        return a - (2.0 * ACC) * fastFloor(a * (1.0 / (2.0 * ACC))) - ACC;
    }

    inline uint32_t addr(int s, int older, bool tbl) const {
        if (tbl) {
            uint32_t a = uint32_t(int32_t(slotOffset(s)) + older) & (RAM_WORDS - 1);
            return a;
        }
        return uint32_t(ptr + int32_t(slotOffset(s)) + older) & (RAM_WORDS - 1);
    }

    // The AN1x microcode reads its noise generator through M_CAPTURE2, once for each voice, and scales it by the
    // Noise level. Each read gives a new white noise word in the delay and table RAM range.
    inline double noiseWord() {
        noise_ = noise_ * 1664525u + 1013904223u;
        return double(int16_t(noise_ >> 16)) * (SAT / 32768.0);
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

    inline void queueR(int reg, double v) { m_rqB[(n + LAT) & 3]  = { reg > 0 ? uint16_t(kROff + reg) : uint16_t(kRSink), v }; }
    inline void queueD(int cel, double v) { m_dqB[(n + DLAT) & 3] = { uint16_t(kMOff + cel), v }; }
    inline void queueT(int reg, double v) { m_tqB[(n + LAT) & 3]  = { uint16_t(kTOff + reg), v }; }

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
            double v = o.tfrac ? (w - fastFloor(w))
                               : clip2(w, -32768.0, 32767.0) * (1.0 / 32768.0);
            queueT(o.tn, v);
        } else if (o.tn) {
            queueT(o.tn, bank_[kCoefOff + st]);
        }
    }

    inline double adder(const Op& o) const {
        const double lacc = bank_[kAccOff];
        switch (o.asel) {
            case A_P: return lacc;
            case A_R: return o.sr ? x : lacc * (1.0 / 32768.0);
            case A_M: return o.sm ? src : lacc * (1.0 / 32768.0);
            default:  return 0.0;
        }
    }

    inline void aluOnly(const Op& o) {
        psrc = src;
        src = bank_[kMOff + o.sm];
        double y = o.sub ? -adder(o) : adder(o);
        y *= RSCALE[o.shift];
        if (o.dr && !o.rcopy) queueR(o.dr, mode(y, o.clamp));
        const double lacc = accmode(y, o.clamp);
        bank_[kAccOff] = lacc;
        if (o.cmp) m_flag = (lacc > 0.0) - (lacc < 0.0);
    }

#if defined(__clang__) || defined(__GNUC__)
    __attribute__((noinline))
#elif defined(_MSC_VER)
    __declspec(noinline)
#endif
    void stepSlow(int st) {
        const Op& o = ops[st];
        double* const bk = bank_;

        if (o.ctlop) {
            if (o.tn && !o.tw) queueT(o.tn, bk[kCoefOff + st]);
            if (o.cskipAlu) {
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
        const uint16_t fl = fastOps[st].flags;

        // Delay/Table RAM read
        if (fl & F_MEM_READ) {
            int older = (o.memop & 4) ? 1 : 0;
            int idxOff = 0;
            if (o.idxa) {
                int ia = curIdx();
                idxOff = o.wrap12 ? (ia & 0x0FFF) : ia;
            } else if (o.idxb) {
                idxOff = curIdxB();
            }
            uint32_t a = addr(s, older + idxOff, o.tbl != 0);
            pushHist(st, ram[a]);
        }

        // m cell moves from hardware sources
        if (fl & (F_DM_PRE_IO | F_CAPTURE)) {
            int c = o.dm;
            switch (o.msrc) {
                case M_SERIAL:
                case M_SERIAL2:
                case M_EG:
                    queueD(c, in[o.msrc][page]);
                    break;
                case M_LFO:
                    queueD(c, lfo[(page - 1) & 15]);
                    break;
                case M_CAPTURE:
                    queueD(c, captured(bk[kMOff + c], st));
                    break;
                case M_CAPTURE2:
                    queueD(c, noiseWord());
                    break;
                default:
                    break;
            }
        }

        if (o.sout) out[page] = bk[kMOff + o.sm];

        if (st < m_skipAlu) return;

        if (cls != 2 && cls != 3) {
            px = x; haspx = hasx; hasx = (o.sr != 0);
            x = bk[o.sr];
        }

        if (cls == 1) {
            psrc = src; src = bk[kMOff + o.sm];
            double a = adder(o);
            double v = LOADK * bk[kCoefOff + st] + (o.sub ? -a : a);
            v *= RSCALE[route];
            if (o.dr) queueR(o.dr, mode(v, mo));
            const double lacc = accmode(v, mo);
            bk[kAccOff] = lacc;
            if (o.cmp) m_flag = (lacc > 0.0) - (lacc < 0.0);
            if (o.msrc == M_RESULT && o.dm && (o.dwr || !o.dr)) {
                queueD(o.dm, clip(lacc, DSAT));
            }
            if (fl & F_TW_ALU || fastOps[st].tSink != kTSink) tWrite(o, st, lacc);
            if (fl & F_IDX) {
                if (o.idxw) {
                    if (o.wdata) queueIB(fastFloor(lacc * idxScale));
                    else         queueI(fastFloor(lacc * idxScale));
                } else {
                    queueI(fastFloor(mode(lacc, mo) * 16.0));
                }
            }
            if (fl & F_WDATA) {
                if (fl & F_MEM_WRITE) {
                    haswl = false;
                } else {
                    wlatch = clip(lacc, SAT);
                    haswl = true;
                }
            }
            if (fl & F_MEM_WRITE) {
                double outv = clip(lacc, SAT);
                if (haswl) { outv = wlatch; haswl = false; }
                ram[addr(s, o.idxa ? curIdx() : 0, o.tbl != 0)] = outv;
            }
            return;
        }

        if (cls == 0) {
            if ((fl & F_MEM_WRITE) && haswl) {
                ram[addr(s, o.idxa ? curIdx() : 0, o.tbl != 0)] = wlatch;
                haswl = false;
            }
            if (o.alu) aluOnly(o);
            return;
        }

        // Classes 2 and 3 (with side-effects)
        const FastOp& fo = fastOps[st];
        double xv = bk[o.sr];
        px = x; haspx = hasx; x = xv; hasx = (o.sr != 0);
        psrc = src; src = bk[kMOff + o.sm];
        double yRaw = (bk[fo.gOff] * bk[fo.m2Off] + bk[fo.aOff] * kAScale[fo.pack & 7u]) * RSCALE[fo.smShift >> 6];
        double yMod = 0.0;
        const bool needMod = (o.dr && !o.rcopy) || o.idxw2;
        if (needMod) yMod = mode(yRaw, mo);

        if (o.dr && o.rcopy) {
            queueR(o.dr, haspx ? px : xv);
        } else if (o.dr) {
            queueR(o.dr, yMod);
        }

        const double y = (mo != 0 && needMod) ? yMod : accmode(yRaw, mo);
        bk[kAccOff] = y;
        if (o.cmp) {
            m_flag = (y > 0.0) - (y < 0.0);
            m_ovf = (mo == 0) && (yRaw >= RANGE || yRaw < -RANGE);
        }

        if (fl & (F_DM_PREV | F_DM_POST_R)) {
            int c = o.dm;
            if (o.msrc == M_PREVIOUS) {
                queueD(c, psrc);
            } else if (o.msrc == M_RESULT && (!(o.m2m && o.asel == A_NONE) || o.dm != o.sm)) {
                queueD(c, clip(y, DSAT));
            }
        }

        if (fl & F_TW_ALU || fastOps[st].tSink != kTSink) tWrite(o, st, y);
        if (fl & F_IDX) {
            if (o.idxw) {
                if (o.wdata) queueIB(fastFloor(y * idxScale));
                else         queueI(fastFloor(y * idxScale));
            } else {
                queueI(fastFloor(yMod * 16.0));
            }
        }

        if (fl & (F_WDATA | F_MEM_WRITE)) {
            double outv = clip(y, SAT);
            if (fl & F_WDATA) {
                if (fl & F_MEM_WRITE) {
                    haswl = false;
                } else {
                    wlatch = outv;
                    haswl = true;
                }
            }
            if (fl & F_MEM_WRITE) {
                if (haswl) {
                    outv = wlatch;
                    haswl = false;
                }
                ram[addr(s, o.idxa ? curIdx() : 0, o.tbl != 0)] = outv;
            }
        }
    }
};

} // namespace openan1x
