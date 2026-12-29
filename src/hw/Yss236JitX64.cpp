// SPDX-License-Identifier: BSD-3-Clause
#include "hw/Yss236JitX64.h"
#include "hw/Yss236Core.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <mutex>
#include <vector>

#if defined(__x86_64__) || defined(_M_X64)
#define OPENAN1X_JIT_X64 1
#if defined(_MSC_VER)
#include <intrin.h>
#else
#include <cpuid.h>
#endif
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#if !defined(MAP_ANONYMOUS) && defined(MAP_ANON)
#define MAP_ANONYMOUS MAP_ANON
#endif
#endif
#else
#define OPENAN1X_JIT_X64 0
#endif

namespace openan1x {

#if OPENAN1X_JIT_X64

struct Yss236JitProgram {
    uint8_t* codeBuf = nullptr;
    size_t   codeCap = 0;
    uint32_t codeLen = 0;
    uint64_t keyHash = 0;
    bool     hasMutableRam = false;
    uint16_t progSnap[Yss236Core::STEPS][5]{};
    const void* entryFn = nullptr;
    const void* dualEntryFn = nullptr;

    ~Yss236JitProgram() noexcept {
        if (codeBuf == nullptr) return;
#if defined(_WIN32)
        VirtualFree(codeBuf, 0, MEM_RELEASE);
#else
        munmap(codeBuf, codeCap);
#endif
        codeBuf = nullptr;
    }
};

namespace {

enum RegX64 : uint8_t {
    RAX = 0, RCX = 1, RDX = 2, RBX = 3,
    RSP = 4, RBP = 5, RSI = 6, RDI = 7,
    R8  = 8, R9  = 9, R10 = 10, R11 = 11,
    R12 = 12, R13 = 13, R14 = 14, R15 = 15
};

enum XmmX64 : uint8_t {
    XMM0 = 0, XMM1 = 1, XMM2 = 2, XMM3 = 3, XMM4 = 4,
    XMM5 = 5, XMM6 = 6, XMM7 = 7, XMM8 = 8, XMM9 = 9
};

// Single-chip stack frame (432 bytes, 16-byte aligned after 5 pushes + return address = 48 bytes)
constexpr int32_t kFrameBytes  = 432;
constexpr int32_t kOffRamRing  = 0;
constexpr int32_t kOffRqVal    = 128;
constexpr int32_t kOffDqVal    = 160;
constexpr int32_t kOffTqVal    = 192;
constexpr int32_t kOffIqVal    = 224;
constexpr int32_t kOffIbqVal   = 256;
constexpr int32_t kOffRqReg    = 288;
constexpr int32_t kOffDqReg    = 304;
constexpr int32_t kOffTqReg    = 320;
constexpr int32_t kOffIqReg    = 336;
constexpr int32_t kOffIbqReg   = 352;
constexpr int32_t kOffWinXmm   = 368;

// Dual-chip packed-double (__m128d) stack frame (800 bytes, 16-byte aligned after 7 pushes + return = 64 bytes)
constexpr int32_t kDualFrameBytes = 800;
constexpr int32_t kDualOffRamRing = 0;   // 16 * 16B = 256B
constexpr int32_t kDualOffRqVal   = 256; //  4 * 16B =  64B
constexpr int32_t kDualOffDqVal   = 320; //  4 * 16B =  64B
constexpr int32_t kDualOffTqVal   = 384; //  4 * 16B =  64B
constexpr int32_t kDualOffIqVal   = 448; //  4 * 16B =  64B
constexpr int32_t kDualOffIbqVal  = 512; //  4 * 16B =  64B
constexpr int32_t kDualOffRqReg0  = 576;
constexpr int32_t kDualOffRqReg1  = 592;
constexpr int32_t kDualOffDqReg0  = 608;
constexpr int32_t kDualOffDqReg1  = 624;
constexpr int32_t kDualOffTqReg0  = 640;
constexpr int32_t kDualOffTqReg1  = 656;
constexpr int32_t kDualOffIqReg0  = 672;
constexpr int32_t kDualOffIqReg1  = 688;
constexpr int32_t kDualOffIbqReg0 = 704;
constexpr int32_t kDualOffIbqReg1 = 720;
constexpr int32_t kDualOffWinXmm  = 736;

// 16-byte aligned duplicated { val, val } constant pool at offset 0 of page-aligned code buffer
constexpr uint32_t kPoolAbsMask     =   0;
constexpr uint32_t kPoolTwo52       =  16;
constexpr uint32_t kPoolOne         =  32;
constexpr uint32_t kPool4           =  48;
constexpr uint32_t kPool16          =  64;
constexpr uint32_t kPool128         =  80;
constexpr uint32_t kPoolNeg128      =  96;
constexpr uint32_t kPoolClipHi      = 112;
constexpr uint32_t kPool256         = 128;
constexpr uint32_t kPool512         = 144;
constexpr uint32_t kPoolInv256      = 160;
constexpr uint32_t kPoolInv512      = 176;
constexpr uint32_t kPoolInv1024     = 192;
constexpr uint32_t kPoolPosInv32768 = 208;
constexpr uint32_t kPoolNegInv32768 = 224;
constexpr uint32_t kPoolPos32767    = 240;
constexpr uint32_t kPoolNeg32768    = 256;
constexpr uint32_t kPoolBytes       = 272;

bool detectSse41() noexcept {
#if defined(_MSC_VER)
    int info[4]{};
    __cpuid(info, 1);
    return (info[2] & (1 << 19)) != 0;
#else
    unsigned eax = 0, ebx = 0, ecx = 0, edx = 0;
    if (!__get_cpuid(1, &eax, &ebx, &ecx, &edx))
        return false;
    return (ecx & (1u << 19)) != 0u;
#endif
}

bool hasSse41() noexcept {
    static const bool kSse41 = detectSse41();
    return kSse41;
}

template <typename T, typename M>
int32_t memberOff(const T& obj, const M& member) noexcept {
    return static_cast<int32_t>(
        reinterpret_cast<const uint8_t*>(&member) - reinterpret_cast<const uint8_t*>(&obj));
}

uint64_t fnv1a64(const void* data, size_t len) noexcept {
    const auto* bytes = static_cast<const uint8_t*>(data);
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; ++i) {
        h ^= static_cast<uint64_t>(bytes[i]);
        h *= 1099511628211ULL;
    }
    return h;
}

std::mutex& jitCacheMutex() noexcept {
    static std::mutex m;
    return m;
}

std::vector<std::shared_ptr<const Yss236JitProgram>>& jitCache() noexcept {
    static std::vector<std::shared_ptr<const Yss236JitProgram>> cache;
    return cache;
}

struct X64Emit {
    std::vector<uint8_t> buf;

    uint32_t pos() const noexcept { return static_cast<uint32_t>(buf.size()); }

    void emit8(uint8_t b) { buf.push_back(b); }
    void emit32(uint32_t v) {
        const size_t at = buf.size();
        buf.resize(at + 4u);
        std::memcpy(buf.data() + at, &v, 4u);
    }
    void emit64(uint64_t v) {
        const size_t at = buf.size();
        buf.resize(at + 8u);
        std::memcpy(buf.data() + at, &v, 8u);
    }
    void emitDoublePair(double d) {
        uint64_t bits = 0;
        std::memcpy(&bits, &d, 8u);
        emit64(bits);
        emit64(bits);
    }

    void patchRel8(uint32_t patchAt, uint32_t target) noexcept {
        const int32_t rel = static_cast<int32_t>(target) - static_cast<int32_t>(patchAt + 1u);
        buf[patchAt] = static_cast<uint8_t>(static_cast<int8_t>(rel));
    }
    void patchRel32(uint32_t patchAt, uint32_t target) noexcept {
        const int32_t rel = static_cast<int32_t>(target) - static_cast<int32_t>(patchAt + 4u);
        std::memcpy(buf.data() + patchAt, &rel, 4u);
    }

    void emitRex(bool w, uint8_t reg, uint8_t rm, uint8_t idx = 0) {
        const uint8_t rex = static_cast<uint8_t>(
            0x40u | (w ? 0x08u : 0u)
                  | ((reg & 8u) ? 0x04u : 0u)
                  | ((idx & 8u) ? 0x02u : 0u)
                  | ((rm  & 8u) ? 0x01u : 0u));
        if (rex != 0x40u) emit8(rex);
    }
    void emitRexByte(uint8_t reg, uint8_t rm) {
        const uint8_t rex = static_cast<uint8_t>(
            0x40u | ((reg & 8u) ? 0x04u : 0u) | ((rm & 8u) ? 0x01u : 0u));
        if (rex != 0x40u || reg >= 4u || rm >= 4u) emit8(rex);
    }

    void emitModRmDisp(uint8_t reg, uint8_t base, int32_t disp) {
        const uint8_t b3 = base & 7u;
        const uint8_t r3 = reg & 7u;
        if (disp == 0 && b3 != RBP) {
            emit8(static_cast<uint8_t>((0x00u << 6) | (r3 << 3) | b3));
            if (b3 == RSP) emit8(0x24u);
            return;
        }
        if (disp >= -128 && disp <= 127) {
            emit8(static_cast<uint8_t>((0x01u << 6) | (r3 << 3) | b3));
            if (b3 == RSP) emit8(0x24u);
            emit8(static_cast<uint8_t>(static_cast<int8_t>(disp)));
            return;
        }
        emit8(static_cast<uint8_t>((0x02u << 6) | (r3 << 3) | b3));
        if (b3 == RSP) emit8(0x24u);
        emit32(static_cast<uint32_t>(disp));
    }

    void emitModRmSib(uint8_t reg, uint8_t base, uint8_t idx, uint8_t scalePow, int32_t disp = 0) {
        const uint8_t b3 = base & 7u;
        const uint8_t i3 = idx & 7u;
        const uint8_t r3 = reg & 7u;
        const uint8_t sib = static_cast<uint8_t>(((scalePow & 3u) << 6) | (i3 << 3) | b3);
        if (disp == 0 && b3 != RBP) {
            emit8(static_cast<uint8_t>((0x00u << 6) | (r3 << 3) | 4u));
            emit8(sib);
            return;
        }
        if (disp >= -128 && disp <= 127) {
            emit8(static_cast<uint8_t>((0x01u << 6) | (r3 << 3) | 4u));
            emit8(sib);
            emit8(static_cast<uint8_t>(static_cast<int8_t>(disp)));
            return;
        }
        emit8(static_cast<uint8_t>((0x02u << 6) | (r3 << 3) | 4u));
        emit8(sib);
        emit32(static_cast<uint32_t>(disp));
    }

    void emitModRmRip(uint8_t reg, uint32_t targetOffset) {
        emit8(static_cast<uint8_t>(((reg & 7u) << 3) | 5u));
        const int32_t rel = static_cast<int32_t>(targetOffset) - static_cast<int32_t>(pos() + 4u);
        emit32(static_cast<uint32_t>(rel));
    }

    // GPR instructions
    void push64(uint8_t r) {
        if (r & 8u) emit8(0x41u);
        emit8(static_cast<uint8_t>(0x50u + (r & 7u)));
    }
    void pop64(uint8_t r) {
        if (r & 8u) emit8(0x41u);
        emit8(static_cast<uint8_t>(0x58u + (r & 7u)));
    }
    void ret() { emit8(0xC3u); }

    void mov64(uint8_t dst, uint8_t src) {
        if (dst == src) return;
        emitRex(true, src, dst);
        emit8(0x89u);
        emit8(static_cast<uint8_t>(0xC0u | ((src & 7u) << 3) | (dst & 7u)));
    }
    void mov32(uint8_t dst, uint8_t src) {
        if (dst == src) return;
        emitRex(false, src, dst);
        emit8(0x89u);
        emit8(static_cast<uint8_t>(0xC0u | ((src & 7u) << 3) | (dst & 7u)));
    }
    void lea64(uint8_t dst, uint8_t base, int32_t disp) {
        emitRex(true, dst, base);
        emit8(0x8Du);
        emitModRmDisp(dst, base, disp);
    }
    void subRspImm(int32_t imm) {
        emitRex(true, 0, RSP);
        emit8(0x81u);
        emit8(0xECu);
        emit32(static_cast<uint32_t>(imm));
    }
    void addRspImm(int32_t imm) {
        emitRex(true, 0, RSP);
        emit8(0x81u);
        emit8(0xC4u);
        emit32(static_cast<uint32_t>(imm));
    }
    void xor32(uint8_t dst, uint8_t src) {
        emitRex(false, src, dst);
        emit8(0x31u);
        emit8(static_cast<uint8_t>(0xC0u | ((src & 7u) << 3) | (dst & 7u)));
    }
    void movImm32(uint8_t dst, uint32_t imm) {
        if (imm == 0u) {
            xor32(dst, dst);
            return;
        }
        if (dst & 8u) emit8(0x41u);
        emit8(static_cast<uint8_t>(0xB8u + (dst & 7u)));
        emit32(imm);
    }
    void load32(uint8_t dst, uint8_t base, int32_t disp) {
        emitRex(false, dst, base);
        emit8(0x8Bu);
        emitModRmDisp(dst, base, disp);
    }
    void store32(uint8_t base, int32_t disp, uint8_t src) {
        emitRex(false, src, base);
        emit8(0x89u);
        emitModRmDisp(src, base, disp);
    }
    void storeImm32(uint8_t base, int32_t disp, uint32_t imm) {
        emitRex(false, 0, base);
        emit8(0xC7u);
        emitModRmDisp(0, base, disp);
        emit32(imm);
    }
    void store8(uint8_t base, int32_t disp, uint8_t srcByte) {
        emitRexByte(srcByte, base);
        emit8(0x88u);
        emitModRmDisp(srcByte, base, disp);
    }
    void storeImm8(uint8_t base, int32_t disp, uint8_t imm) {
        emitRex(false, 0, base);
        emit8(0xC6u);
        emitModRmDisp(0, base, disp);
        emit8(imm);
    }
    void cmpMem8Imm(uint8_t base, int32_t disp, uint8_t imm) {
        emitRex(false, 0, base);
        emit8(0x80u);
        emitModRmDisp(7, base, disp);
        emit8(imm);
    }
    void add32(uint8_t dst, uint8_t src) {
        emitRex(false, src, dst);
        emit8(0x01u);
        emit8(static_cast<uint8_t>(0xC0u | ((src & 7u) << 3) | (dst & 7u)));
    }
    void add32Mem(uint8_t dst, uint8_t base, int32_t disp) {
        emitRex(false, dst, base);
        emit8(0x03u);
        emitModRmDisp(dst, base, disp);
    }
    void sub32(uint8_t dst, uint8_t src) {
        emitRex(false, src, dst);
        emit8(0x29u);
        emit8(static_cast<uint8_t>(0xC0u | ((src & 7u) << 3) | (dst & 7u)));
    }
    void add32Imm(uint8_t dst, int32_t imm) {
        if (imm == 0) return;
        emitRex(false, 0, dst);
        if (imm >= -128 && imm <= 127) {
            emit8(0x83u);
            emit8(static_cast<uint8_t>(0xC0u | (dst & 7u)));
            emit8(static_cast<uint8_t>(static_cast<int8_t>(imm)));
            return;
        }
        emit8(0x81u);
        emit8(static_cast<uint8_t>(0xC0u | (dst & 7u)));
        emit32(static_cast<uint32_t>(imm));
    }
    void and32Imm(uint8_t dst, uint32_t imm) {
        emitRex(false, 0, dst);
        if (imm <= 127u) {
            emit8(0x83u);
            emit8(static_cast<uint8_t>(0xE0u | (dst & 7u)));
            emit8(static_cast<uint8_t>(imm));
            return;
        }
        emit8(0x81u);
        emit8(static_cast<uint8_t>(0xE0u | (dst & 7u)));
        emit32(imm);
    }
    void shr32Imm(uint8_t dst, uint8_t sh) {
        if (sh == 0u) return;
        emitRex(false, 0, dst);
        if (sh == 1u) {
            emit8(0xD1u);
            emit8(static_cast<uint8_t>(0xE8u | (dst & 7u)));
            return;
        }
        emit8(0xC1u);
        emit8(static_cast<uint8_t>(0xE8u | (dst & 7u)));
        emit8(sh);
    }
    void imul32Imm(uint8_t dst, uint8_t src, uint32_t imm) {
        emitRex(false, dst, src);
        emit8(0x69u);
        emit8(static_cast<uint8_t>(0xC0u | ((dst & 7u) << 3) | (src & 7u)));
        emit32(imm);
    }
    void sar32Imm(uint8_t dst, uint8_t sh) {
        emitRex(false, 0, dst);
        emit8(0xC1u);
        emit8(static_cast<uint8_t>(0xF8u | (dst & 7u)));
        emit8(sh);
    }
    void test32(uint8_t r1, uint8_t r2) {
        emitRex(false, r2, r1);
        emit8(0x85u);
        emit8(static_cast<uint8_t>(0xC0u | ((r2 & 7u) << 3) | (r1 & 7u)));
    }
    void cmp32Imm(uint8_t r, uint32_t imm) {
        emitRex(false, 0, r);
        if (imm <= 127u) {
            emit8(0x83u);
            emit8(static_cast<uint8_t>(0xF8u | (r & 7u)));
            emit8(static_cast<uint8_t>(imm));
            return;
        }
        emit8(0x81u);
        emit8(static_cast<uint8_t>(0xF8u | (r & 7u)));
        emit32(imm);
    }
    void setaByte(uint8_t dstByteReg) {
        emitRexByte(0, dstByteReg);
        emit8(0x0Fu);
        emit8(0x97u);
        emit8(static_cast<uint8_t>(0xC0u | (dstByteReg & 7u)));
    }

    // Control transfer
    uint32_t jccShortPlaceholder(uint8_t cc) {
        emit8(static_cast<uint8_t>(0x70u + (cc & 0xFu)));
        const uint32_t p = pos();
        emit8(0);
        return p;
    }
    uint32_t jccNearPlaceholder(uint8_t cc) {
        emit8(0x0Fu);
        emit8(static_cast<uint8_t>(0x80u + (cc & 0xFu)));
        const uint32_t p = pos();
        emit32(0);
        return p;
    }
    void callRel32To(uint32_t targetOffset) {
        emit8(0xE8u);
        const int32_t rel = static_cast<int32_t>(targetOffset) - static_cast<int32_t>(pos() + 4u);
        emit32(static_cast<uint32_t>(rel));
    }

    // SSE2 / SSE4.1 SIMD helpers (mandatory prefix BEFORE REX)
    void emitSimdHead(uint8_t prefix, bool w, uint8_t op, uint8_t reg, uint8_t rm, uint8_t idx = 0) {
        if (prefix != 0u) emit8(prefix);
        emitRex(w, reg, rm, idx);
        emit8(0x0Fu);
        emit8(op);
    }
    void emitSimd3A(uint8_t prefix, uint8_t op3a, uint8_t reg, uint8_t rm, uint8_t imm8) {
        if (prefix != 0u) emit8(prefix);
        emitRex(false, reg, rm);
        emit8(0x0Fu);
        emit8(0x3Au);
        emit8(op3a);
        emit8(static_cast<uint8_t>(0xC0u | ((reg & 7u) << 3) | (rm & 7u)));
        emit8(imm8);
    }

    void movupsSave(uint8_t base, int32_t disp, uint8_t xmmSrc) {
        emitSimdHead(0u, false, 0x11u, xmmSrc, base);
        emitModRmDisp(xmmSrc, base, disp);
    }
    void movupsLoad(uint8_t xmmDst, uint8_t base, int32_t disp) {
        emitSimdHead(0u, false, 0x10u, xmmDst, base);
        emitModRmDisp(xmmDst, base, disp);
    }

    // Packed-double (PD) 128-bit SSE2/SSE4.1 instructions
    void movapdReg(uint8_t dst, uint8_t src) {
        if (dst == src) return;
        emitSimdHead(0x66u, false, 0x28u, dst, src);
        emit8(static_cast<uint8_t>(0xC0u | ((dst & 7u) << 3) | (src & 7u)));
    }
    void movapdLoad(uint8_t dst, uint8_t base, int32_t disp) {
        emitSimdHead(0x66u, false, 0x28u, dst, base);
        emitModRmDisp(dst, base, disp);
    }
    void movapdStore(uint8_t base, int32_t disp, uint8_t src) {
        emitSimdHead(0x66u, false, 0x29u, src, base);
        emitModRmDisp(src, base, disp);
    }
    void movapdRip(uint8_t dst, uint32_t poolOff) {
        emitSimdHead(0x66u, false, 0x28u, dst, 0);
        emitModRmRip(dst, poolOff);
    }
    void movhpdLoad(uint8_t dst, uint8_t base, int32_t disp) {
        emitSimdHead(0x66u, false, 0x16u, dst, base);
        emitModRmDisp(dst, base, disp);
    }
    void movhpdStore(uint8_t base, int32_t disp, uint8_t src) {
        emitSimdHead(0x66u, false, 0x17u, src, base);
        emitModRmDisp(src, base, disp);
    }
    void movhpdStoreIdx8(uint8_t base, uint8_t idx, uint8_t src) {
        emitSimdHead(0x66u, false, 0x17u, src, base, idx);
        emitModRmSib(src, base, idx, 3, 0);
    }
    void unpcklpdReg(uint8_t dst, uint8_t src) {
        emitSimdHead(0x66u, false, 0x14u, dst, src);
        emit8(static_cast<uint8_t>(0xC0u | ((dst & 7u) << 3) | (src & 7u)));
    }
    void unpckhpdReg(uint8_t dst, uint8_t src) {
        emitSimdHead(0x66u, false, 0x15u, dst, src);
        emit8(static_cast<uint8_t>(0xC0u | ((dst & 7u) << 3) | (src & 7u)));
    }
    void xorpdReg(uint8_t dst, uint8_t src) {
        emitSimdHead(0x66u, false, 0x57u, dst, src);
        emit8(static_cast<uint8_t>(0xC0u | ((dst & 7u) << 3) | (src & 7u)));
    }
    void andpdReg(uint8_t dst, uint8_t src) {
        emitSimdHead(0x66u, false, 0x54u, dst, src);
        emit8(static_cast<uint8_t>(0xC0u | ((dst & 7u) << 3) | (src & 7u)));
    }
    void andpdRip(uint8_t dst, uint32_t poolOff) {
        emitSimdHead(0x66u, false, 0x54u, dst, 0);
        emitModRmRip(dst, poolOff);
    }
    void andnpdReg(uint8_t dst, uint8_t src) {
        emitSimdHead(0x66u, false, 0x55u, dst, src);
        emit8(static_cast<uint8_t>(0xC0u | ((dst & 7u) << 3) | (src & 7u)));
    }
    void andnpdMem(uint8_t dst, uint8_t base, int32_t disp) {
        emitSimdHead(0x66u, false, 0x55u, dst, base);
        emitModRmDisp(dst, base, disp);
    }
    void orpdReg(uint8_t dst, uint8_t src) {
        emitSimdHead(0x66u, false, 0x56u, dst, src);
        emit8(static_cast<uint8_t>(0xC0u | ((dst & 7u) << 3) | (src & 7u)));
    }
    void addpdReg(uint8_t dst, uint8_t src) {
        emitSimdHead(0x66u, false, 0x58u, dst, src);
        emit8(static_cast<uint8_t>(0xC0u | ((dst & 7u) << 3) | (src & 7u)));
    }
    void addpdRip(uint8_t dst, uint32_t poolOff) {
        emitSimdHead(0x66u, false, 0x58u, dst, 0);
        emitModRmRip(dst, poolOff);
    }
    void subpdReg(uint8_t dst, uint8_t src) {
        emitSimdHead(0x66u, false, 0x5Cu, dst, src);
        emit8(static_cast<uint8_t>(0xC0u | ((dst & 7u) << 3) | (src & 7u)));
    }
    void subpdRip(uint8_t dst, uint32_t poolOff) {
        emitSimdHead(0x66u, false, 0x5Cu, dst, 0);
        emitModRmRip(dst, poolOff);
    }
    void mulpdReg(uint8_t dst, uint8_t src) {
        emitSimdHead(0x66u, false, 0x59u, dst, src);
        emit8(static_cast<uint8_t>(0xC0u | ((dst & 7u) << 3) | (src & 7u)));
    }
    void mulpdRip(uint8_t dst, uint32_t poolOff) {
        emitSimdHead(0x66u, false, 0x59u, dst, 0);
        emitModRmRip(dst, poolOff);
    }
    void minpdReg(uint8_t dst, uint8_t src) {
        emitSimdHead(0x66u, false, 0x5Du, dst, src);
        emit8(static_cast<uint8_t>(0xC0u | ((dst & 7u) << 3) | (src & 7u)));
    }
    void minpdRip(uint8_t dst, uint32_t poolOff) {
        emitSimdHead(0x66u, false, 0x5Du, dst, 0);
        emitModRmRip(dst, poolOff);
    }
    void maxpdReg(uint8_t dst, uint8_t src) {
        emitSimdHead(0x66u, false, 0x5Fu, dst, src);
        emit8(static_cast<uint8_t>(0xC0u | ((dst & 7u) << 3) | (src & 7u)));
    }
    void maxpdRip(uint8_t dst, uint32_t poolOff) {
        emitSimdHead(0x66u, false, 0x5Fu, dst, 0);
        emitModRmRip(dst, poolOff);
    }
    void cmppdReg(uint8_t dst, uint8_t src, uint8_t imm8) {
        emitSimdHead(0x66u, false, 0xC2u, dst, src);
        emit8(static_cast<uint8_t>(0xC0u | ((dst & 7u) << 3) | (src & 7u)));
        emit8(imm8);
    }
    void movmskpd(uint8_t r32, uint8_t xmmSrc) {
        emitSimdHead(0x66u, false, 0x50u, r32, xmmSrc);
        emit8(static_cast<uint8_t>(0xC0u | ((r32 & 7u) << 3) | (xmmSrc & 7u)));
    }
    void roundpdReg(uint8_t dst, uint8_t src, uint8_t imm8) {
        emitSimd3A(0x66u, 0x09u, dst, src, imm8);
    }
    void roundsdReg(uint8_t dst, uint8_t src, uint8_t imm8) {
        emitSimd3A(0x66u, 0x0Bu, dst, src, imm8);
    }

    // Scalar-double (SD) & conversion SSE2 instructions
    void movsdReg(uint8_t dst, uint8_t src) {
        if (dst == src) return;
        emitSimdHead(0xF2u, false, 0x10u, dst, src);
        emit8(static_cast<uint8_t>(0xC0u | ((dst & 7u) << 3) | (src & 7u)));
    }
    void movsdLoad(uint8_t dst, uint8_t base, int32_t disp) {
        emitSimdHead(0xF2u, false, 0x10u, dst, base);
        emitModRmDisp(dst, base, disp);
    }
    void movsdStore(uint8_t base, int32_t disp, uint8_t src) {
        emitSimdHead(0xF2u, false, 0x11u, src, base);
        emitModRmDisp(src, base, disp);
    }
    void movsdLoadIdx8(uint8_t dst, uint8_t base, uint8_t idx) {
        emitSimdHead(0xF2u, false, 0x10u, dst, base, idx);
        emitModRmSib(dst, base, idx, 3, 0);
    }
    void movsdStoreIdx8(uint8_t base, uint8_t idx, uint8_t src) {
        emitSimdHead(0xF2u, false, 0x11u, src, base, idx);
        emitModRmSib(src, base, idx, 3, 0);
    }
    void movsdRip(uint8_t dst, uint32_t poolOff) {
        emitSimdHead(0xF2u, false, 0x10u, dst, 0);
        emitModRmRip(dst, poolOff);
    }
    void cvtss2sdIdx4(uint8_t dst, uint8_t base, uint8_t idx) {
        emitSimdHead(0xF3u, false, 0x5Au, dst, base, idx);
        emitModRmSib(dst, base, idx, 2, 0);
    }

    void addsdReg(uint8_t dst, uint8_t src) {
        emitSimdHead(0xF2u, false, 0x58u, dst, src);
        emit8(static_cast<uint8_t>(0xC0u | ((dst & 7u) << 3) | (src & 7u)));
    }
    void addsdMem(uint8_t dst, uint8_t base, int32_t disp) {
        emitSimdHead(0xF2u, false, 0x58u, dst, base);
        emitModRmDisp(dst, base, disp);
    }
    void addsdRip(uint8_t dst, uint32_t poolOff) {
        emitSimdHead(0xF2u, false, 0x58u, dst, 0);
        emitModRmRip(dst, poolOff);
    }
    void subsdReg(uint8_t dst, uint8_t src) {
        emitSimdHead(0xF2u, false, 0x5Cu, dst, src);
        emit8(static_cast<uint8_t>(0xC0u | ((dst & 7u) << 3) | (src & 7u)));
    }
    void subsdMem(uint8_t dst, uint8_t base, int32_t disp) {
        emitSimdHead(0xF2u, false, 0x5Cu, dst, base);
        emitModRmDisp(dst, base, disp);
    }
    void subsdRip(uint8_t dst, uint32_t poolOff) {
        emitSimdHead(0xF2u, false, 0x5Cu, dst, 0);
        emitModRmRip(dst, poolOff);
    }
    void mulsdMem(uint8_t dst, uint8_t base, int32_t disp) {
        emitSimdHead(0xF2u, false, 0x59u, dst, base);
        emitModRmDisp(dst, base, disp);
    }
    void mulsdRip(uint8_t dst, uint32_t poolOff) {
        emitSimdHead(0xF2u, false, 0x59u, dst, 0);
        emitModRmRip(dst, poolOff);
    }
    void minsdReg(uint8_t dst, uint8_t src) {
        emitSimdHead(0xF2u, false, 0x5Du, dst, src);
        emit8(static_cast<uint8_t>(0xC0u | ((dst & 7u) << 3) | (src & 7u)));
    }
    void minsdRip(uint8_t dst, uint32_t poolOff) {
        emitSimdHead(0xF2u, false, 0x5Du, dst, 0);
        emitModRmRip(dst, poolOff);
    }
    void maxsdReg(uint8_t dst, uint8_t src) {
        emitSimdHead(0xF2u, false, 0x5Fu, dst, src);
        emit8(static_cast<uint8_t>(0xC0u | ((dst & 7u) << 3) | (src & 7u)));
    }
    void maxsdRip(uint8_t dst, uint32_t poolOff) {
        emitSimdHead(0xF2u, false, 0x5Fu, dst, 0);
        emitModRmRip(dst, poolOff);
    }
    void ucomisdReg(uint8_t a, uint8_t b) {
        emitSimdHead(0x66u, false, 0x2Eu, a, b);
        emit8(static_cast<uint8_t>(0xC0u | ((a & 7u) << 3) | (b & 7u)));
    }
    void ucomisdRip(uint8_t a, uint32_t poolOff) {
        emitSimdHead(0x66u, false, 0x2Eu, a, 0);
        emitModRmRip(a, poolOff);
    }
    void cvttsd2si64(uint8_t r64, uint8_t xmmSrc) {
        emitSimdHead(0xF2u, true, 0x2Cu, r64, xmmSrc);
        emit8(static_cast<uint8_t>(0xC0u | ((r64 & 7u) << 3) | (xmmSrc & 7u)));
    }
    void cvttsd2si32Mem(uint8_t r32, uint8_t base, int32_t disp) {
        emitSimdHead(0xF2u, false, 0x2Cu, r32, base);
        emitModRmDisp(r32, base, disp);
    }
    void cvtsi2sd64(uint8_t xmmDst, uint8_t r64) {
        emitSimdHead(0xF2u, true, 0x2Au, xmmDst, r64);
        emit8(static_cast<uint8_t>(0xC0u | ((xmmDst & 7u) << 3) | (r64 & 7u)));
    }
    void cvtsi2sd32(uint8_t xmmDst, uint8_t r32) {
        emitSimdHead(0xF2u, false, 0x2Au, xmmDst, r32);
        emit8(static_cast<uint8_t>(0xC0u | ((xmmDst & 7u) << 3) | (r32 & 7u)));
    }
};

struct StepWriteInfo {
    uint16_t rqDst  = Yss236Core::kRSink;
    uint16_t dqDst  = Yss236Core::kMSink;
    uint16_t tqDst  = Yss236Core::kTSink;
    bool rqCond     = false;
    bool dqCond     = false;
    bool tqCond     = false;
    bool writesIq   = false;
    bool iqCond     = false;
    bool writesIbq  = false;
    bool ibqCond    = false;
};

} // namespace

Yss236JitX64::Yss236JitX64() noexcept = default;
Yss236JitX64::~Yss236JitX64() noexcept = default;
Yss236JitX64::Yss236JitX64(const Yss236JitX64&) noexcept = default;
Yss236JitX64& Yss236JitX64::operator=(const Yss236JitX64&) noexcept = default;
Yss236JitX64::Yss236JitX64(Yss236JitX64&&) noexcept = default;
Yss236JitX64& Yss236JitX64::operator=(Yss236JitX64&&) noexcept = default;

void Yss236JitX64::invalidate() noexcept {
    prog_.reset();
    attempted_ = false;
}

bool Yss236JitX64::canRunDualWith(const Yss236JitX64& other) const noexcept {
    return prog_ != nullptr && prog_ == other.prog_ && prog_->dualEntryFn != nullptr;
}

bool Yss236JitX64::compile(const Yss236Core& core) noexcept {
    prog_.reset();
    attempted_ = true;

    for (int st = 0; st < Yss236Core::STEPS; ++st) {
        const auto& fo = core.fastOps[st];
        const auto& o  = core.ops[st];
        if ((fo.flags & Yss236Core::F_SUPER_SLOW) != 0)
            return false;
        if (o.gate != 0 || o.cskip != 0)
            return false;
    }

    const uint64_t keyHash = fnv1a64(core.prog, sizeof(core.prog))
                           ^ (core.hasMutableRam ? 0x9E3779B97F4A7C15ULL : 0ULL);
    {
        std::lock_guard<std::mutex> lk(jitCacheMutex());
        for (const auto& entry : jitCache()) {
            if (entry->keyHash == keyHash
                && entry->hasMutableRam == core.hasMutableRam
                && std::memcmp(entry->progSnap, core.prog, sizeof(core.prog)) == 0) {
                prog_ = entry;
                return true;
            }
        }
    }

    // 1. Static analysis: cskipAlu windows, M_CAPTURE targets, F_RCOPY liveness, and LAT=3 queue writes
    std::array<bool, Yss236Core::STEPS> canSkipAlu{};
    for (int st = 0; st < Yss236Core::STEPS; ++st) {
        if ((core.fastOps[st].flags & Yss236Core::F_CTL) != 0 && core.ops[st].cskipAlu != 0) {
            const int end = std::min<int>(Yss236Core::STEPS, (st & 0x100) | int(core.ops[st].target));
            for (int s = st + 1; s < end; ++s)
                canSkipAlu[size_t(s)] = true;
        }
    }

    std::array<int, Yss236Core::STEPS> capSrcStep{};
    capSrcStep.fill(-1);
    std::array<bool, Yss236Core::STEPS> memReadUsed{};
    for (int st = 0; st < Yss236Core::STEPS; ++st) {
        const uint16_t fl = core.fastOps[st].flags;
        if ((fl & Yss236Core::F_CTL) == 0 && (fl & Yss236Core::F_CAPTURE) != 0
            && core.ops[st].msrc == Yss236Core::M_CAPTURE) {
            for (int d = Yss236Core::CAPMIN; d <= 11; ++d) {
                const int rSt = st - d;
                if (rSt < 0) break;
                const uint16_t rFl = core.fastOps[rSt].flags;
                if ((rFl & Yss236Core::F_CTL) == 0 && (rFl & Yss236Core::F_MEM_READ) != 0) {
                    capSrcStep[size_t(st)] = rSt;
                    memReadUsed[size_t(rSt)] = true;
                    break;
                }
            }
        }
    }

    std::array<bool, Yss236Core::STEPS> xLiveIn{};
    for (int pass = 0; pass < 2; ++pass) {
        for (int s = Yss236Core::STEPS - 1; s >= 0; --s) {
            const uint16_t fl = core.fastOps[s].flags;
            const bool isCtl = (fl & Yss236Core::F_CTL) != 0;
            const bool usesPrevX = !isCtl && ((fl & Yss236Core::F_RCOPY) != 0);
            const bool mayPass = isCtl || canSkipAlu[size_t(s)];
            xLiveIn[size_t(s)] = usesPrevX || (mayPass && xLiveIn[size_t((s + 1) & (Yss236Core::STEPS - 1))]);
        }
    }

    std::array<StepWriteInfo, Yss236Core::STEPS> winfo{};
    for (int st = 0; st < Yss236Core::STEPS; ++st) {
        const auto& fo = core.fastOps[st];
        const auto& o  = core.ops[st];
        const uint16_t fl = fo.flags;
        const bool isCtl = (fl & Yss236Core::F_CTL) != 0;
        const bool cond  = canSkipAlu[size_t(st)];
        auto& wi = winfo[size_t(st)];

        if (isCtl) {
            if (fo.tSink != Yss236Core::kTSink) {
                wi.tqDst = fo.tSink;
                wi.tqCond = false;
            }
            continue;
        }

        if (fo.drSink != Yss236Core::kRSink) {
            wi.rqDst = fo.drSink;
            wi.rqCond = cond;
        }
        if ((fl & (Yss236Core::F_DM_PRE_IO | Yss236Core::F_CAPTURE)) != 0) {
            wi.dqDst = uint16_t(Yss236Core::kMOff + o.dm);
            wi.dqCond = false;
        } else if ((fl & Yss236Core::F_DM_POST_R) != 0) {
            wi.dqDst = fo.dmSink;
            wi.dqCond = cond;
        }
        if ((fl & Yss236Core::F_TW_ALU) != 0) {
            wi.tqDst = uint16_t(Yss236Core::kTOff + o.tn);
            wi.tqCond = cond;
        } else if (fo.tSink != Yss236Core::kTSink) {
            wi.tqDst = fo.tSink;
            wi.tqCond = cond;
        }
        if ((fl & Yss236Core::F_IDX) != 0) {
            if (o.idxw && o.wdata) {
                wi.writesIbq = true;
                wi.ibqCond = cond;
            } else {
                wi.writesIq = true;
                wi.iqCond = cond;
            }
        }
    }

    // 2. Member offsets into Yss236Core
    const int32_t offBank     = memberOff(core, core.bank_[0]);
    const int32_t offSlotOff  = memberOff(core, core.slotOff_[0]);
    const int32_t offOut      = memberOff(core, core.out[0]);
    const int32_t offX        = memberOff(core, core.x);
    const int32_t offHasX     = memberOff(core, core.hasx);
    const int32_t offPtr      = memberOff(core, core.ptr);
    const int32_t offNoise    = memberOff(core, core.noise_);
    const int32_t offIdxScale = memberOff(core, core.idxScale);
    const int32_t offSkipAlu  = memberOff(core, core.m_skipAlu);
    const int32_t offFlag     = memberOff(core, core.m_flag);
    const int32_t offOvf      = memberOff(core, core.m_ovf);
    const int32_t offRqB      = memberOff(core, core.m_rqB[0]);
    const int32_t offDqB      = memberOff(core, core.m_dqB[0]);
    const int32_t offTqB      = memberOff(core, core.m_tqB[0]);
    const int32_t offIqB      = memberOff(core, core.m_iqB[0]);
    const int32_t offIbqB     = memberOff(core, core.m_ibqB[0]);
    constexpr int32_t kPendStride = static_cast<int32_t>(sizeof(Yss236Core::BankPend));
    const int32_t offPendV = memberOff(core.m_rqB[0], core.m_rqB[0].v);
    const bool sse41 = hasSse41();

    X64Emit em;
    em.buf.reserve(98304u);

    // 3. Emit 16-byte-aligned duplicated { val, val } constant pool at offset 0
    em.emit64(0x7FFFFFFFFFFFFFFFULL);
    em.emit64(0x7FFFFFFFFFFFFFFFULL);
    em.emitDoublePair(4503599627370496.0);
    em.emitDoublePair(1.0);
    em.emitDoublePair(4.0);
    em.emitDoublePair(16.0);
    em.emitDoublePair(Yss236Core::RANGE);
    em.emitDoublePair(-Yss236Core::RANGE);
    em.emitDoublePair(Yss236Core::RANGE - 1.0 / 256.0);
    em.emitDoublePair(2.0 * Yss236Core::RANGE);
    em.emitDoublePair(2.0 * Yss236Core::ACC);
    em.emitDoublePair(1.0 / 256.0);
    em.emitDoublePair(1.0 / 512.0);
    em.emitDoublePair(Yss236Core::SAT / 32768.0);
    em.emitDoublePair(1.0 / 32768.0);
    em.emitDoublePair(-1.0 / 32768.0);
    em.emitDoublePair(32767.0);
    em.emitDoublePair(-32768.0);
    if (em.pos() != kPoolBytes)
        return false;

    // 4. Non-SSE4.1 software floor subroutines + scalar/packed clamp0 wrap subroutines
    uint32_t offSubFastFloor = 0;
    uint32_t offSubDualFastFloor = 0;
    if (!sse41) {
        offSubFastFloor = em.pos();
        em.movsdReg(XMM3, XMM0);
        em.andpdRip(XMM3, kPoolAbsMask);
        em.movsdRip(XMM4, kPoolTwo52);
        em.ucomisdReg(XMM4, XMM3);
        const uint32_t jDone = em.jccShortPlaceholder(0x6u);
        em.cvttsd2si64(RAX, XMM0);
        em.xorpdReg(XMM3, XMM3);
        em.cvtsi2sd64(XMM3, RAX);
        em.ucomisdReg(XMM3, XMM0);
        const uint32_t jNoSub = em.jccShortPlaceholder(0x6u);
        em.subsdRip(XMM3, kPoolOne);
        em.patchRel8(jNoSub, em.pos());
        em.movsdReg(XMM0, XMM3);
        em.patchRel8(jDone, em.pos());
        em.ret();

        offSubDualFastFloor = em.pos();
        em.subRspImm(40);
        em.movapdStore(RSP, 0, XMM2);
        em.movapdStore(RSP, 16, XMM0);
        em.callRel32To(offSubFastFloor);
        em.movsdReg(XMM2, XMM0);
        em.movapdLoad(XMM0, RSP, 16);
        em.unpckhpdReg(XMM0, XMM0);
        em.callRel32To(offSubFastFloor);
        em.unpcklpdReg(XMM2, XMM0);
        em.movapdReg(XMM0, XMM2);
        em.movapdLoad(XMM2, RSP, 0);
        em.addRspImm(40);
        em.ret();
    }

    auto emitFloorSd = [&](uint8_t xmmReg) {
        if (sse41) {
            em.roundsdReg(xmmReg, xmmReg, 0x09u);
            em.addsdReg(xmmReg, XMM9);
        } else {
            if (xmmReg != XMM0) em.movsdReg(XMM0, xmmReg);
            em.callRel32To(offSubFastFloor);
            if (xmmReg != XMM0) em.movsdReg(xmmReg, XMM0);
        }
    };

    auto emitFloorPd = [&](uint8_t xmmReg) {
        if (sse41) {
            em.roundpdReg(xmmReg, xmmReg, 0x09u);
            em.addpdReg(xmmReg, XMM9);
        } else {
            if (xmmReg != XMM0) em.movapdReg(XMM0, xmmReg);
            em.callRel32To(offSubDualFastFloor);
            if (xmmReg != XMM0) em.movapdReg(xmmReg, XMM0);
        }
    };

    const uint32_t offSubWrapClamp0 = em.pos();
    {
        em.movsdReg(XMM5, XMM0);
        em.addsdReg(XMM0, XMM6);
        em.movsdReg(XMM2, XMM0);
        em.mulsdRip(XMM0, kPoolInv256);
        emitFloorSd(XMM0);
        em.mulsdRip(XMM0, kPool256);
        em.subsdReg(XMM2, XMM0);
        em.subsdReg(XMM2, XMM6);

        em.movsdReg(XMM4, XMM5);
        em.addsdRip(XMM4, kPool256);
        em.ucomisdReg(XMM4, XMM9);
        const uint32_t jWrapAcc1 = em.jccShortPlaceholder(0x2u);
        em.ucomisdRip(XMM4, kPool512);
        const uint32_t jWrapAcc2 = em.jccShortPlaceholder(0x3u);
        em.movsdReg(XMM1, XMM5);
        em.movsdReg(XMM0, XMM2);
        em.ret();

        em.patchRel8(jWrapAcc1, em.pos());
        em.patchRel8(jWrapAcc2, em.pos());
        em.movsdReg(XMM0, XMM4);
        em.mulsdRip(XMM0, kPoolInv512);
        emitFloorSd(XMM0);
        em.mulsdRip(XMM0, kPool512);
        em.subsdReg(XMM4, XMM0);
        em.subsdRip(XMM4, kPool256);
        em.movsdReg(XMM1, XMM4);
        em.movsdReg(XMM0, XMM2);
        em.ret();
    }

    // Dual-chip packed-double clamp0 wrap helper:
    //   Input:  XMM0 = [yRaw0, yRaw1], XMM2 = [ovfMask0, ovfMask1] (~0ULL on overflowing lane)
    //   Output: XMM0 = [ym0, ym1], XMM1 = [yAcc0, yAcc1]; preserves EDX and XMM6..XMM9
    const uint32_t offSubDualWrapClamp0 = em.pos();
    {
        em.subRspImm(40);
        em.movapdStore(RSP, 0, XMM0);
        em.movapdStore(RSP, 16, XMM2);

        em.addpdReg(XMM0, XMM6);
        em.movapdReg(XMM2, XMM0);
        em.mulpdRip(XMM0, kPoolInv256);
        emitFloorPd(XMM0);
        em.mulpdRip(XMM0, kPool256);
        em.subpdReg(XMM2, XMM0);
        em.subpdReg(XMM2, XMM6);

        em.movapdLoad(XMM3, RSP, 16);
        em.andpdReg(XMM2, XMM3);
        em.andnpdMem(XMM3, RSP, 0);
        em.orpdReg(XMM2, XMM3);

        em.movapdLoad(XMM1, RSP, 0);
        em.addpdRip(XMM1, kPool256);
        em.movapdReg(XMM0, XMM1);
        em.mulpdRip(XMM0, kPoolInv512);
        emitFloorPd(XMM0);
        em.mulpdRip(XMM0, kPool512);
        em.movapdReg(XMM3, XMM1);
        em.subpdReg(XMM3, XMM0);
        em.subpdRip(XMM3, kPool256);

        em.movapdReg(XMM0, XMM9);
        em.cmppdReg(XMM0, XMM1, 2u); // 0.0 <= aa
        em.movapdRip(XMM4, kPool512);
        em.cmppdReg(XMM1, XMM4, 1u); // aa < 512.0
        em.andpdReg(XMM0, XMM1);     // inRangeMask

        em.movapdLoad(XMM4, RSP, 0);
        em.andpdReg(XMM4, XMM0);
        em.andnpdReg(XMM0, XMM3);
        em.orpdReg(XMM4, XMM0);

        em.movapdReg(XMM1, XMM4);
        em.movapdReg(XMM0, XMM2);
        em.addRspImm(40);
        em.ret();
    }

    // -------------------------------------------------------------------------
    // 5. Single-Chip Entry: void jitPass(Yss236Core* core, const void* memBase)
    // -------------------------------------------------------------------------
    const uint32_t offEntry = em.pos();
    {
        em.push64(RBX);
        em.push64(RBP);
        em.push64(R12);
        em.push64(R13);
        em.push64(R14);
        em.subRspImm(kFrameBytes);
#if defined(_WIN32)
        em.movupsSave(RSP, kOffWinXmm +  0, XMM6);
        em.movupsSave(RSP, kOffWinXmm + 16, XMM7);
        em.movupsSave(RSP, kOffWinXmm + 32, XMM8);
        em.movupsSave(RSP, kOffWinXmm + 48, XMM9);
        em.mov64(RBX, RCX);
        em.mov64(R13, RDX);
#else
        em.mov64(RBX, RDI);
        em.mov64(R13, RSI);
#endif
        em.lea64(R12, RBX, offBank);
        em.load32(R14, RBX, offPtr);
        em.xor32(RBP, RBP);

        em.movsdRip(XMM6, kPool128);
        em.movsdRip(XMM7, kPoolNeg128);
        em.movsdRip(XMM8, kPoolClipHi);
        em.xorpdReg(XMM9, XMM9);

        auto emitCommitCorePend = [&](int32_t baseOff, int slot, uint32_t sinkId) {
            const int32_t off = baseOff + slot * kPendStride;
            em.load32(RAX, RBX, off);
            em.movsdLoad(XMM0, RBX, off + offPendV);
            em.movsdStoreIdx8(R12, RAX, XMM0);
            em.storeImm32(RBX, off, sinkId);
        };

        auto emitQueueStore = [&](int st, int32_t valStackBase, int32_t regStackBase,
                                  int32_t corePendBase, uint16_t dstReg, bool isCond, uint8_t xmmSrc) {
            const int sl = st & 3;
            if (st >= Yss236Core::STEPS - Yss236Core::LAT) {
                const int32_t off = corePendBase + sl * kPendStride;
                em.storeImm32(RBX, off, dstReg);
                em.movsdStore(RBX, off + offPendV, xmmSrc);
                return;
            }
            em.movsdStore(RSP, valStackBase + sl * 8, xmmSrc);
            if (isCond)
                em.storeImm32(RSP, regStackBase + sl * 4, dstReg);
        };

        for (int st = 0; st < Yss236Core::STEPS; ++st) {
            if (st < Yss236Core::LAT) {
                const int cSlot = (st + 1) & 3;
                emitCommitCorePend(offRqB,  cSlot, Yss236Core::kRSink);
                emitCommitCorePend(offDqB,  cSlot, Yss236Core::kMSink);
                emitCommitCorePend(offTqB,  cSlot, Yss236Core::kTSink);
                emitCommitCorePend(offIqB,  cSlot, Yss236Core::kRSink);
                emitCommitCorePend(offIbqB, cSlot, Yss236Core::kRSink);
            } else {
                const int p = st - Yss236Core::LAT;
                const int sl = p & 3;
                const auto& pwi = winfo[size_t(p)];
                if (pwi.rqDst != Yss236Core::kRSink) {
                    em.movsdLoad(XMM0, RSP, kOffRqVal + sl * 8);
                    if (pwi.rqCond) {
                        em.load32(RAX, RSP, kOffRqReg + sl * 4);
                        em.movsdStoreIdx8(R12, RAX, XMM0);
                    } else {
                        em.movsdStore(R12, int32_t(pwi.rqDst) * 8, XMM0);
                    }
                }
                if (pwi.dqDst != Yss236Core::kMSink) {
                    em.movsdLoad(XMM0, RSP, kOffDqVal + sl * 8);
                    if (pwi.dqCond) {
                        em.load32(RAX, RSP, kOffDqReg + sl * 4);
                        em.movsdStoreIdx8(R12, RAX, XMM0);
                    } else {
                        em.movsdStore(R12, int32_t(pwi.dqDst) * 8, XMM0);
                    }
                }
                if (pwi.tqDst != Yss236Core::kTSink) {
                    em.movsdLoad(XMM0, RSP, kOffTqVal + sl * 8);
                    if (pwi.tqCond) {
                        em.load32(RAX, RSP, kOffTqReg + sl * 4);
                        em.movsdStoreIdx8(R12, RAX, XMM0);
                    } else {
                        em.movsdStore(R12, int32_t(pwi.tqDst) * 8, XMM0);
                    }
                }
                if (pwi.writesIq) {
                    em.movsdLoad(XMM0, RSP, kOffIqVal + sl * 8);
                    if (pwi.iqCond) {
                        em.load32(RAX, RSP, kOffIqReg + sl * 4);
                        em.movsdStoreIdx8(R12, RAX, XMM0);
                    } else {
                        em.movsdStore(R12, Yss236Core::kIdxOff * 8, XMM0);
                    }
                }
                if (pwi.writesIbq) {
                    em.movsdLoad(XMM0, RSP, kOffIbqVal + sl * 8);
                    if (pwi.ibqCond) {
                        em.load32(RAX, RSP, kOffIbqReg + sl * 4);
                        em.movsdStoreIdx8(R12, RAX, XMM0);
                    } else {
                        em.movsdStore(R12, Yss236Core::kIdxBOff * 8, XMM0);
                    }
                }
            }

            const auto& fo = core.fastOps[st];
            const auto& o  = core.ops[st];
            const uint16_t fl = fo.flags;
            const auto& wi = winfo[size_t(st)];

            if ((fl & Yss236Core::F_CTL) != 0) {
                if (wi.tqDst != Yss236Core::kTSink) {
                    em.movsdLoad(XMM0, R12, (Yss236Core::kCoefOff + st) * 8);
                    emitQueueStore(st, kOffTqVal, kOffTqReg, offTqB, wi.tqDst, false, XMM0);
                }
                if (o.cskipAlu != 0) {
                    const uint32_t skipTarget = uint32_t((st & 0x100) | int(o.target));
                    em.cmpMem8Imm(RBX, offOvf, 0u);
                    const uint32_t jNoSkip = em.jccShortPlaceholder(0x5u);
                    em.movImm32(RBP, skipTarget);
                    em.patchRel8(jNoSkip, em.pos());
                }
                continue;
            }

            if ((fl & Yss236Core::F_MEM_READ) != 0 && memReadUsed[size_t(st)]) {
                em.load32(RAX, RBX, offSlotOff + (st >> 2) * 4);
                if ((o.memop & 4u) != 0u)
                    em.add32Imm(RAX, 1);
                if (o.idxa != 0u) {
                    em.cvttsd2si32Mem(RCX, R12, Yss236Core::kIdxOff * 8);
                    if (o.wrap12 != 0u)
                        em.and32Imm(RCX, 0x0FFFu);
                    em.add32(RAX, RCX);
                } else if (o.idxb != 0u) {
                    em.cvttsd2si32Mem(RCX, R12, Yss236Core::kIdxBOff * 8);
                    em.add32(RAX, RCX);
                }
                if (o.tbl == 0u)
                    em.add32(RAX, R14);
                em.and32Imm(RAX, Yss236Core::RAM_WORDS - 1);

                if (core.hasMutableRam) {
                    em.movsdLoadIdx8(XMM0, R13, RAX);
                } else {
                    em.xorpdReg(XMM0, XMM0);
                    em.cmp32Imm(RAX, Yss236Core::MASK_ROM_WORDS);
                    const uint32_t jZero = em.jccShortPlaceholder(0x3u);
                    em.cvtss2sdIdx4(XMM0, R13, RAX);
                    em.patchRel8(jZero, em.pos());
                }
                em.movsdStore(RSP, kOffRamRing + (st & 15) * 8, XMM0);
            }

            if ((fl & Yss236Core::F_DM_PRE_IO) != 0) {
                em.movsdLoad(XMM0, R12, int32_t(fo.dmSrcOff) * 8);
                emitQueueStore(st, kOffDqVal, kOffDqReg, offDqB, wi.dqDst, false, XMM0);
            } else if ((fl & Yss236Core::F_CAPTURE) != 0) {
                const uint16_t dst = uint16_t(Yss236Core::kMOff + o.dm);
                if (o.msrc == Yss236Core::M_CAPTURE2) {
                    em.load32(RAX, RBX, offNoise);
                    em.imul32Imm(RAX, RAX, 1664525u);
                    em.add32Imm(RAX, 1013904223);
                    em.store32(RBX, offNoise, RAX);
                    em.sar32Imm(RAX, 16u);
                    em.xorpdReg(XMM0, XMM0);
                    em.cvtsi2sd32(XMM0, RAX);
                    em.mulsdRip(XMM0, kPoolInv1024);
                } else {
                    const int capSt = capSrcStep[size_t(st)];
                    if (capSt >= 0)
                        em.movsdLoad(XMM0, RSP, kOffRamRing + (capSt & 15) * 8);
                    else
                        em.movsdLoad(XMM0, R12, int32_t(dst) * 8);
                }
                emitQueueStore(st, kOffDqVal, kOffDqReg, offDqB, dst, false, XMM0);
            }

            if ((fl & Yss236Core::F_SOUT) != 0) {
                const int page = (st >> 5) & 15;
                const int sm = fo.smShift & 0x3Fu;
                em.movsdLoad(XMM0, R12, (Yss236Core::kMOff + sm) * 8);
                em.movsdStore(RBX, offOut + page * 8, XMM0);
            }

            uint32_t jSkipAlu = 0;
            if (canSkipAlu[size_t(st)]) {
                if (st < Yss236Core::STEPS - Yss236Core::LAT) {
                    const int sl = st & 3;
                    if (wi.rqCond)  em.storeImm32(RSP, kOffRqReg  + sl * 4, Yss236Core::kRSink);
                    if (wi.dqCond)  em.storeImm32(RSP, kOffDqReg  + sl * 4, Yss236Core::kMSink);
                    if (wi.tqCond)  em.storeImm32(RSP, kOffTqReg  + sl * 4, Yss236Core::kTSink);
                    if (wi.iqCond)  em.storeImm32(RSP, kOffIqReg  + sl * 4, Yss236Core::kRSink);
                    if (wi.ibqCond) em.storeImm32(RSP, kOffIbqReg + sl * 4, Yss236Core::kRSink);
                }
                em.cmp32Imm(RBP, uint32_t(st));
                jSkipAlu = em.jccNearPlaceholder(0xFu);
            }

            const uint8_t pk = fo.pack;
            const uint8_t aScaleIdx = pk & 7u;
            const uint8_t cl = (pk >> 3) & 3u;
            const uint8_t shift = fo.smShift >> 6;
            const bool isCmp = (pk & 0x20u) != 0u;
            const bool isCls23Cmp = isCmp && ((pk & 0x40u) != 0u);

            if (fo.gOff == Yss236Core::kOneOff) {
                em.movsdLoad(XMM0, R12, int32_t(fo.m2Off) * 8);
            } else {
                em.movsdLoad(XMM0, R12, int32_t(fo.gOff) * 8);
                em.mulsdMem(XMM0, R12, int32_t(fo.m2Off) * 8);
            }

            switch (aScaleIdx) {
                case 0: em.addsdReg(XMM0, XMM9); break;
                case 1: em.addsdMem(XMM0, R12, int32_t(fo.aOff) * 8); break;
                case 2: em.subsdMem(XMM0, R12, int32_t(fo.aOff) * 8); break;
                case 3:
                    em.movsdLoad(XMM1, R12, int32_t(fo.aOff) * 8);
                    em.mulsdRip(XMM1, kPoolPosInv32768);
                    em.addsdReg(XMM0, XMM1);
                    break;
                default:
                    em.movsdLoad(XMM1, R12, int32_t(fo.aOff) * 8);
                    em.mulsdRip(XMM1, kPoolNegInv32768);
                    em.addsdReg(XMM0, XMM1);
                    break;
            }

            if (shift == 1u)      em.addsdReg(XMM0, XMM0);
            else if (shift == 2u) em.mulsdRip(XMM0, kPool4);
            else if (shift == 3u) em.mulsdRip(XMM0, kPool16);

            if (cl == 1u) {
                em.minsdReg(XMM0, XMM8);
                em.maxsdReg(XMM0, XMM7);
                em.movsdReg(XMM1, XMM0);
                if (isCls23Cmp)
                    em.storeImm8(RBX, offOvf, 0u);
            } else if (cl == 2u) {
                em.minsdReg(XMM0, XMM8);
                em.maxsdReg(XMM0, XMM9);
                em.movsdReg(XMM1, XMM0);
                if (isCls23Cmp)
                    em.storeImm8(RBX, offOvf, 0u);
            } else {
                em.movsdReg(XMM1, XMM0);
                if (isCls23Cmp)
                    em.storeImm8(RBX, offOvf, 0u);
                em.ucomisdReg(XMM0, XMM6);
                const uint32_t jWrapHi = em.jccShortPlaceholder(0x3u);
                em.ucomisdReg(XMM7, XMM0);
                const uint32_t jNoWrap = em.jccShortPlaceholder(0x6u);
                em.patchRel8(jWrapHi, em.pos());
                if (isCls23Cmp)
                    em.storeImm8(RBX, offOvf, 1u);
                em.callRel32To(offSubWrapClamp0);
                em.patchRel8(jNoWrap, em.pos());
            }

            const bool needSaveX = xLiveIn[size_t((st + 1) & (Yss236Core::STEPS - 1))];
            if ((fl & Yss236Core::F_RCOPY) != 0) {
                em.movsdLoad(XMM2, R12, int32_t(fo.sr) * 8);
                em.cmpMem8Imm(RBX, offHasX, 0u);
                const uint32_t jUseXv = em.jccShortPlaceholder(0x4u);
                em.movsdLoad(XMM2, RBX, offX);
                em.patchRel8(jUseXv, em.pos());
                if (wi.rqDst != Yss236Core::kRSink)
                    emitQueueStore(st, kOffRqVal, kOffRqReg, offRqB, wi.rqDst, wi.rqCond, XMM2);
            } else if (wi.rqDst != Yss236Core::kRSink) {
                emitQueueStore(st, kOffRqVal, kOffRqReg, offRqB, wi.rqDst, wi.rqCond, XMM0);
            }

            if (needSaveX) {
                if (fo.sr == 0u) {
                    em.movsdStore(RBX, offX, XMM9);
                    em.storeImm8(RBX, offHasX, 0u);
                } else {
                    em.movsdLoad(XMM2, R12, int32_t(fo.sr) * 8);
                    em.movsdStore(RBX, offX, XMM2);
                    em.storeImm8(RBX, offHasX, 1u);
                }
            }

            em.movsdStore(R12, Yss236Core::kAccOff * 8, XMM1);

            if ((fl & Yss236Core::F_DM_POST_R) != 0) {
                em.movsdStore(R12, Yss236Core::kClipAccOff * 8, XMM0);
                emitQueueStore(st, kOffDqVal, kOffDqReg, offDqB, wi.dqDst, wi.dqCond, XMM0);
            }

            if ((fl & Yss236Core::F_TW_ALU) != 0) {
                if (o.tfrac != 0u) {
                    const bool preserveYm = (fl & Yss236Core::F_IDX) != 0 && o.idxw == 0u;
                    if (preserveYm)
                        em.movsdReg(XMM5, XMM0);
                    em.mulsdRip(XMM0, (o.idxw2 != 0u) ? kPool16 : kPool256);
                    em.movsdReg(XMM2, XMM0);
                    emitFloorSd(XMM0);
                    em.subsdReg(XMM2, XMM0);
                    emitQueueStore(st, kOffTqVal, kOffTqReg, offTqB, wi.tqDst, wi.tqCond, XMM2);
                    if (preserveYm)
                        em.movsdReg(XMM0, XMM5);
                } else {
                    em.movsdReg(XMM2, XMM0);
                    em.mulsdRip(XMM2, kPool256);
                    em.minsdRip(XMM2, kPoolPos32767);
                    em.maxsdRip(XMM2, kPoolNeg32768);
                    em.mulsdRip(XMM2, kPoolPosInv32768);
                    emitQueueStore(st, kOffTqVal, kOffTqReg, offTqB, wi.tqDst, wi.tqCond, XMM2);
                }
            } else if (wi.tqDst != Yss236Core::kTSink) {
                em.movsdLoad(XMM2, R12, (Yss236Core::kCoefOff + st) * 8);
                emitQueueStore(st, kOffTqVal, kOffTqReg, offTqB, wi.tqDst, wi.tqCond, XMM2);
            }

            if ((fl & Yss236Core::F_IDX) != 0) {
                if (o.idxw != 0u) {
                    em.movsdReg(XMM0, XMM1);
                    em.mulsdMem(XMM0, RBX, offIdxScale);
                    emitFloorSd(XMM0);
                    if (o.wdata != 0u)
                        emitQueueStore(st, kOffIbqVal, kOffIbqReg, offIbqB, Yss236Core::kIdxBOff, wi.ibqCond, XMM0);
                    else
                        emitQueueStore(st, kOffIqVal, kOffIqReg, offIqB, Yss236Core::kIdxOff, wi.iqCond, XMM0);
                } else {
                    em.mulsdRip(XMM0, kPool16);
                    emitFloorSd(XMM0);
                    emitQueueStore(st, kOffIqVal, kOffIqReg, offIqB, Yss236Core::kIdxOff, wi.iqCond, XMM0);
                }
            }

            if (isCmp) {
                em.xor32(RAX, RAX);
                em.xor32(RCX, RCX);
                em.ucomisdReg(XMM1, XMM9);
                em.setaByte(RAX);
                em.ucomisdReg(XMM9, XMM1);
                em.setaByte(RCX);
                em.sub32(RAX, RCX);
                em.store32(RBX, offFlag, RAX);
            }

            if (canSkipAlu[size_t(st)])
                em.patchRel32(jSkipAlu, em.pos());
        }

        em.store32(RBX, offSkipAlu, RBP);
#if defined(_WIN32)
        em.movupsLoad(XMM6, RSP, kOffWinXmm +  0);
        em.movupsLoad(XMM7, RSP, kOffWinXmm + 16);
        em.movupsLoad(XMM8, RSP, kOffWinXmm + 32);
        em.movupsLoad(XMM9, RSP, kOffWinXmm + 48);
#endif
        em.addRspImm(kFrameBytes);
        em.pop64(R14);
        em.pop64(R13);
        em.pop64(R12);
        em.pop64(RBP);
        em.pop64(RBX);
        em.ret();
    }

    // -------------------------------------------------------------------------
    // 6. Dual-Chip Lockstep Packed-Double (__m128d) Entry:
    //    void jitPassDual(Yss236Core* c0, Yss236Core* c1, const void* memBase)
    //    Pinned: RBX=c0, R14=c1, R12=c0->bank_, R15=c1->bank_, R13=memBase, EBP=skip0, ESI=skip1
    // -------------------------------------------------------------------------
    uint32_t offDualEntry = 0;
    if (!core.hasMutableRam) {
        offDualEntry = em.pos();
        em.push64(RBX);
        em.push64(RBP);
        em.push64(R12);
        em.push64(R13);
        em.push64(R14);
        em.push64(R15);
        em.push64(RSI);
        em.subRspImm(kDualFrameBytes);
#if defined(_WIN32)
        em.movupsSave(RSP, kDualOffWinXmm +  0, XMM6);
        em.movupsSave(RSP, kDualOffWinXmm + 16, XMM7);
        em.movupsSave(RSP, kDualOffWinXmm + 32, XMM8);
        em.movupsSave(RSP, kDualOffWinXmm + 48, XMM9);
        em.mov64(RBX, RCX);
        em.mov64(R14, RDX);
        em.mov64(R13, R8);
#else
        em.mov64(RBX, RDI);
        em.mov64(R14, RSI);
        em.mov64(R13, RDX);
#endif
        em.lea64(R12, RBX, offBank);
        em.lea64(R15, R14, offBank);
        em.xor32(RBP, RBP);
        em.xor32(RSI, RSI);

        em.movapdRip(XMM6, kPool128);
        em.movapdRip(XMM7, kPoolNeg128);
        em.movapdRip(XMM8, kPoolClipHi);
        em.xorpdReg(XMM9, XMM9);

        auto loadPair = [&](uint8_t xmmDst, int32_t bankByteDisp) {
            em.movsdLoad(xmmDst, R12, bankByteDisp);
            em.movhpdLoad(xmmDst, R15, bankByteDisp);
        };
        auto storePair = [&](int32_t bankByteDisp, uint8_t xmmSrc) {
            em.movsdStore(R12, bankByteDisp, xmmSrc);
            em.movhpdStore(R15, bankByteDisp, xmmSrc);
        };

        auto emitCommitDualCorePend = [&](int32_t baseOff, int slot, uint32_t sinkId) {
            const int32_t off = baseOff + slot * kPendStride;
            em.load32(RAX, RBX, off);
            em.movsdLoad(XMM0, RBX, off + offPendV);
            em.movsdStoreIdx8(R12, RAX, XMM0);
            em.storeImm32(RBX, off, sinkId);

            em.load32(RCX, R14, off);
            em.movsdLoad(XMM1, R14, off + offPendV);
            em.movsdStoreIdx8(R15, RCX, XMM1);
            em.storeImm32(R14, off, sinkId);
        };

        auto emitDualQueueUncond = [&](int st, int32_t valStackBase, int32_t corePendBase,
                                       uint16_t dstReg, uint8_t xmmSrc) {
            const int sl = st & 3;
            if (st >= Yss236Core::STEPS - Yss236Core::LAT) {
                const int32_t off = corePendBase + sl * kPendStride;
                em.storeImm32(RBX, off, dstReg);
                em.movsdStore(RBX, off + offPendV, xmmSrc);
                em.storeImm32(R14, off, dstReg);
                em.movhpdStore(R14, off + offPendV, xmmSrc);
                return;
            }
            em.movapdStore(RSP, valStackBase + sl * 16, xmmSrc);
        };

        for (int st = 0; st < Yss236Core::STEPS; ++st) {
            // 6a. LAT=3 pipeline commits
            if (st < Yss236Core::LAT) {
                const int cSlot = (st + 1) & 3;
                emitCommitDualCorePend(offRqB,  cSlot, Yss236Core::kRSink);
                emitCommitDualCorePend(offDqB,  cSlot, Yss236Core::kMSink);
                emitCommitDualCorePend(offTqB,  cSlot, Yss236Core::kTSink);
                emitCommitDualCorePend(offIqB,  cSlot, Yss236Core::kRSink);
                emitCommitDualCorePend(offIbqB, cSlot, Yss236Core::kRSink);
            } else {
                const int p = st - Yss236Core::LAT;
                const int sl = p & 3;
                const auto& pwi = winfo[size_t(p)];
                auto commitQueue = [&](uint16_t dst, uint16_t sink, bool cond,
                                       int32_t valBase, int32_t reg0Base, int32_t reg1Base) {
                    if (dst == sink) return;
                    em.movapdLoad(XMM0, RSP, valBase + sl * 16);
                    if (cond) {
                        em.load32(RAX, RSP, reg0Base + sl * 4);
                        em.load32(RCX, RSP, reg1Base + sl * 4);
                        em.movsdStoreIdx8(R12, RAX, XMM0);
                        em.movhpdStoreIdx8(R15, RCX, XMM0);
                    } else {
                        storePair(int32_t(dst) * 8, XMM0);
                    }
                };
                commitQueue(pwi.rqDst, Yss236Core::kRSink, pwi.rqCond, kDualOffRqVal, kDualOffRqReg0, kDualOffRqReg1);
                commitQueue(pwi.dqDst, Yss236Core::kMSink, pwi.dqCond, kDualOffDqVal, kDualOffDqReg0, kDualOffDqReg1);
                commitQueue(pwi.tqDst, Yss236Core::kTSink, pwi.tqCond, kDualOffTqVal, kDualOffTqReg0, kDualOffTqReg1);
                if (pwi.writesIq)
                    commitQueue(Yss236Core::kIdxOff, Yss236Core::kRSink, pwi.iqCond, kDualOffIqVal, kDualOffIqReg0, kDualOffIqReg1);
                if (pwi.writesIbq)
                    commitQueue(Yss236Core::kIdxBOff, Yss236Core::kRSink, pwi.ibqCond, kDualOffIbqVal, kDualOffIbqReg0, kDualOffIbqReg1);
            }

            const auto& fo = core.fastOps[st];
            const auto& o  = core.ops[st];
            const uint16_t fl = fo.flags;
            const auto& wi = winfo[size_t(st)];

            // 6b. Control step (cskipAlu)
            if ((fl & Yss236Core::F_CTL) != 0) {
                if (wi.tqDst != Yss236Core::kTSink) {
                    loadPair(XMM0, (Yss236Core::kCoefOff + st) * 8);
                    emitDualQueueUncond(st, kDualOffTqVal, offTqB, wi.tqDst, XMM0);
                }
                if (o.cskipAlu != 0) {
                    const uint32_t skipTarget = uint32_t((st & 0x100) | int(o.target));
                    em.cmpMem8Imm(RBX, offOvf, 0u);
                    const uint32_t jNoSkip0 = em.jccShortPlaceholder(0x5u);
                    em.movImm32(RBP, skipTarget);
                    em.patchRel8(jNoSkip0, em.pos());

                    em.cmpMem8Imm(R14, offOvf, 0u);
                    const uint32_t jNoSkip1 = em.jccShortPlaceholder(0x5u);
                    em.movImm32(RSI, skipTarget);
                    em.patchRel8(jNoSkip1, em.pos());
                }
                continue;
            }

            // 6c. Pre-ALU operations (unconditional)
            if ((fl & Yss236Core::F_MEM_READ) != 0 && memReadUsed[size_t(st)]) {
                auto emitChipMemRead = [&](uint8_t coreReg, uint8_t bankReg, uint8_t xmmOut) {
                    em.load32(RAX, coreReg, offSlotOff + (st >> 2) * 4);
                    if ((o.memop & 4u) != 0u)
                        em.add32Imm(RAX, 1);
                    if (o.idxa != 0u) {
                        em.cvttsd2si32Mem(RCX, bankReg, Yss236Core::kIdxOff * 8);
                        if (o.wrap12 != 0u)
                            em.and32Imm(RCX, 0x0FFFu);
                        em.add32(RAX, RCX);
                    } else if (o.idxb != 0u) {
                        em.cvttsd2si32Mem(RCX, bankReg, Yss236Core::kIdxBOff * 8);
                        em.add32(RAX, RCX);
                    }
                    if (o.tbl == 0u)
                        em.add32Mem(RAX, coreReg, offPtr);
                    em.and32Imm(RAX, Yss236Core::RAM_WORDS - 1);
                    em.xorpdReg(xmmOut, xmmOut);
                    em.cmp32Imm(RAX, Yss236Core::MASK_ROM_WORDS);
                    const uint32_t jZero = em.jccShortPlaceholder(0x3u);
                    em.cvtss2sdIdx4(xmmOut, R13, RAX);
                    em.patchRel8(jZero, em.pos());
                };
                emitChipMemRead(RBX, R12, XMM0);
                emitChipMemRead(R14, R15, XMM1);
                em.unpcklpdReg(XMM0, XMM1);
                em.movapdStore(RSP, kDualOffRamRing + (st & 15) * 16, XMM0);
            }

            if ((fl & Yss236Core::F_DM_PRE_IO) != 0) {
                loadPair(XMM0, int32_t(fo.dmSrcOff) * 8);
                emitDualQueueUncond(st, kDualOffDqVal, offDqB, wi.dqDst, XMM0);
            } else if ((fl & Yss236Core::F_CAPTURE) != 0) {
                const uint16_t dst = uint16_t(Yss236Core::kMOff + o.dm);
                if (o.msrc == Yss236Core::M_CAPTURE2) {
                    em.load32(RAX, RBX, offNoise);
                    em.imul32Imm(RAX, RAX, 1664525u);
                    em.add32Imm(RAX, 1013904223);
                    em.store32(RBX, offNoise, RAX);
                    em.sar32Imm(RAX, 16u);
                    em.xorpdReg(XMM0, XMM0);
                    em.cvtsi2sd32(XMM0, RAX);

                    em.load32(RCX, R14, offNoise);
                    em.imul32Imm(RCX, RCX, 1664525u);
                    em.add32Imm(RCX, 1013904223);
                    em.store32(R14, offNoise, RCX);
                    em.sar32Imm(RCX, 16u);
                    em.xorpdReg(XMM1, XMM1);
                    em.cvtsi2sd32(XMM1, RCX);

                    em.unpcklpdReg(XMM0, XMM1);
                    em.mulpdRip(XMM0, kPoolInv1024);
                } else {
                    const int capSt = capSrcStep[size_t(st)];
                    if (capSt >= 0)
                        em.movapdLoad(XMM0, RSP, kDualOffRamRing + (capSt & 15) * 16);
                    else
                        loadPair(XMM0, int32_t(dst) * 8);
                }
                emitDualQueueUncond(st, kDualOffDqVal, offDqB, dst, XMM0);
            }

            if ((fl & Yss236Core::F_SOUT) != 0) {
                const int page = (st >> 5) & 15;
                const int sm = fo.smShift & 0x3Fu;
                loadPair(XMM0, (Yss236Core::kMOff + sm) * 8);
                em.movsdStore(RBX, offOut + page * 8, XMM0);
                em.movhpdStore(R14, offOut + page * 8, XMM0);
            }

            // 6d. Optional cskipAlu fast both-skip guard
            const bool isCondStep = canSkipAlu[size_t(st)];
            uint32_t jSkipBoth = 0;
            if (isCondStep) {
                if (st < Yss236Core::STEPS - Yss236Core::LAT) {
                    const int sl = st & 3;
                    if (wi.rqCond) {
                        em.storeImm32(RSP, kDualOffRqReg0 + sl * 4, Yss236Core::kRSink);
                        em.storeImm32(RSP, kDualOffRqReg1 + sl * 4, Yss236Core::kRSink);
                    }
                    if (wi.dqCond) {
                        em.storeImm32(RSP, kDualOffDqReg0 + sl * 4, Yss236Core::kMSink);
                        em.storeImm32(RSP, kDualOffDqReg1 + sl * 4, Yss236Core::kMSink);
                    }
                    if (wi.tqCond) {
                        em.storeImm32(RSP, kDualOffTqReg0 + sl * 4, Yss236Core::kTSink);
                        em.storeImm32(RSP, kDualOffTqReg1 + sl * 4, Yss236Core::kTSink);
                    }
                    if (wi.iqCond) {
                        em.storeImm32(RSP, kDualOffIqReg0 + sl * 4, Yss236Core::kRSink);
                        em.storeImm32(RSP, kDualOffIqReg1 + sl * 4, Yss236Core::kRSink);
                    }
                    if (wi.ibqCond) {
                        em.storeImm32(RSP, kDualOffIbqReg0 + sl * 4, Yss236Core::kRSink);
                        em.storeImm32(RSP, kDualOffIbqReg1 + sl * 4, Yss236Core::kRSink);
                    }
                }
                em.cmp32Imm(RBP, uint32_t(st));
                const uint32_t jRun0 = em.jccShortPlaceholder(0xEu); // JLE (skipAlu0 <= st -> run)
                em.cmp32Imm(RSI, uint32_t(st));
                jSkipBoth = em.jccNearPlaceholder(0xFu); // JG (skipAlu1 > st -> both skip!)
                em.patchRel8(jRun0, em.pos());
            }

            // 6e. Packed-double 2-lane ALU: XMM0 = [yRaw0, yRaw1]
            const uint8_t pk = fo.pack;
            const uint8_t aScaleIdx = pk & 7u;
            const uint8_t cl = (pk >> 3) & 3u;
            const uint8_t shift = fo.smShift >> 6;
            const bool isCmp = (pk & 0x20u) != 0u;
            const bool isCls23Cmp = isCmp && ((pk & 0x40u) != 0u);
            const bool needSaveX = xLiveIn[size_t((st + 1) & (Yss236Core::STEPS - 1))];

            if (fo.gOff == Yss236Core::kOneOff) {
                loadPair(XMM0, int32_t(fo.m2Off) * 8);
            } else {
                loadPair(XMM0, int32_t(fo.gOff) * 8);
                loadPair(XMM1, int32_t(fo.m2Off) * 8);
                em.mulpdReg(XMM0, XMM1);
            }

            switch (aScaleIdx) {
                case 0: em.addpdReg(XMM0, XMM9); break;
                case 1:
                    loadPair(XMM1, int32_t(fo.aOff) * 8);
                    em.addpdReg(XMM0, XMM1);
                    break;
                case 2:
                    loadPair(XMM1, int32_t(fo.aOff) * 8);
                    em.subpdReg(XMM0, XMM1);
                    break;
                case 3:
                    loadPair(XMM1, int32_t(fo.aOff) * 8);
                    em.mulpdRip(XMM1, kPoolPosInv32768);
                    em.addpdReg(XMM0, XMM1);
                    break;
                default:
                    loadPair(XMM1, int32_t(fo.aOff) * 8);
                    em.mulpdRip(XMM1, kPoolNegInv32768);
                    em.addpdReg(XMM0, XMM1);
                    break;
            }

            if (shift == 1u)      em.addpdReg(XMM0, XMM0);
            else if (shift == 2u) em.mulpdRip(XMM0, kPool4);
            else if (shift == 3u) em.mulpdRip(XMM0, kPool16);

            // 6f. Packed clamp -> XMM0 = [ym0, ym1], XMM1 = [yAcc0, yAcc1], EDX = ovfBits (if isCls23Cmp)
            if (cl == 1u) {
                em.minpdReg(XMM0, XMM8);
                em.maxpdReg(XMM0, XMM7);
                em.movapdReg(XMM1, XMM0);
                if (isCls23Cmp) em.xor32(RDX, RDX);
            } else if (cl == 2u) {
                em.minpdReg(XMM0, XMM8);
                em.maxpdReg(XMM0, XMM9);
                em.movapdReg(XMM1, XMM0);
                if (isCls23Cmp) em.xor32(RDX, RDX);
            } else {
                em.movapdReg(XMM1, XMM0);
                em.movapdReg(XMM2, XMM6);
                em.cmppdReg(XMM2, XMM0, 2u); // 128.0 <= yRaw
                em.movapdReg(XMM3, XMM0);
                em.cmppdReg(XMM3, XMM7, 1u); // yRaw < -128.0
                em.orpdReg(XMM2, XMM3);
                em.movmskpd(RAX, XMM2);
                if (isCls23Cmp) em.mov32(RDX, RAX);
                em.test32(RAX, RAX);
                const uint32_t jNoWrap = em.jccShortPlaceholder(0x4u); // JZ (neither lane overflowed)
                em.callRel32To(offSubDualWrapClamp0);
                em.patchRel8(jNoWrap, em.pos());
            }

            if (!isCondStep) {
                // 6g. Unconditional 2-lane commit (502/512 steps)
                if ((fl & Yss236Core::F_RCOPY) != 0) {
                    em.movsdLoad(XMM2, R12, int32_t(fo.sr) * 8);
                    em.cmpMem8Imm(RBX, offHasX, 0u);
                    const uint32_t jX0 = em.jccShortPlaceholder(0x4u);
                    em.movsdLoad(XMM2, RBX, offX);
                    em.patchRel8(jX0, em.pos());

                    em.movsdLoad(XMM3, R15, int32_t(fo.sr) * 8);
                    em.cmpMem8Imm(R14, offHasX, 0u);
                    const uint32_t jX1 = em.jccShortPlaceholder(0x4u);
                    em.movsdLoad(XMM3, R14, offX);
                    em.patchRel8(jX1, em.pos());

                    em.unpcklpdReg(XMM2, XMM3);
                    if (wi.rqDst != Yss236Core::kRSink)
                        emitDualQueueUncond(st, kDualOffRqVal, offRqB, wi.rqDst, XMM2);
                } else if (wi.rqDst != Yss236Core::kRSink) {
                    emitDualQueueUncond(st, kDualOffRqVal, offRqB, wi.rqDst, XMM0);
                }

                if (needSaveX) {
                    if (fo.sr == 0u) {
                        em.movsdStore(RBX, offX, XMM9);
                        em.storeImm8(RBX, offHasX, 0u);
                        em.movsdStore(R14, offX, XMM9);
                        em.storeImm8(R14, offHasX, 0u);
                    } else {
                        loadPair(XMM2, int32_t(fo.sr) * 8);
                        em.movsdStore(RBX, offX, XMM2);
                        em.storeImm8(RBX, offHasX, 1u);
                        em.movhpdStore(R14, offX, XMM2);
                        em.storeImm8(R14, offHasX, 1u);
                    }
                }

                storePair(Yss236Core::kAccOff * 8, XMM1);

                if ((fl & Yss236Core::F_DM_POST_R) != 0) {
                    storePair(Yss236Core::kClipAccOff * 8, XMM0);
                    emitDualQueueUncond(st, kDualOffDqVal, offDqB, wi.dqDst, XMM0);
                }

                if ((fl & Yss236Core::F_TW_ALU) != 0) {
                    if (o.tfrac != 0u) {
                        const bool preserveYm = (fl & Yss236Core::F_IDX) != 0 && o.idxw == 0u;
                        if (preserveYm)
                            em.movapdReg(XMM5, XMM0);
                        em.mulpdRip(XMM0, (o.idxw2 != 0u) ? kPool16 : kPool256);
                        em.movapdReg(XMM2, XMM0);
                        emitFloorPd(XMM0);
                        em.subpdReg(XMM2, XMM0);
                        emitDualQueueUncond(st, kDualOffTqVal, offTqB, wi.tqDst, XMM2);
                        if (preserveYm)
                            em.movapdReg(XMM0, XMM5);
                    } else {
                        em.movapdReg(XMM2, XMM0);
                        em.mulpdRip(XMM2, kPool256);
                        em.minpdRip(XMM2, kPoolPos32767);
                        em.maxpdRip(XMM2, kPoolNeg32768);
                        em.mulpdRip(XMM2, kPoolPosInv32768);
                        emitDualQueueUncond(st, kDualOffTqVal, offTqB, wi.tqDst, XMM2);
                    }
                } else if (wi.tqDst != Yss236Core::kTSink) {
                    loadPair(XMM2, (Yss236Core::kCoefOff + st) * 8);
                    emitDualQueueUncond(st, kDualOffTqVal, offTqB, wi.tqDst, XMM2);
                }

                if ((fl & Yss236Core::F_IDX) != 0) {
                    if (o.idxw != 0u) {
                        em.movapdReg(XMM0, XMM1);
                        em.movsdLoad(XMM2, RBX, offIdxScale);
                        em.movhpdLoad(XMM2, R14, offIdxScale);
                        em.mulpdReg(XMM0, XMM2);
                        emitFloorPd(XMM0);
                        if (o.wdata != 0u)
                            emitDualQueueUncond(st, kDualOffIbqVal, offIbqB, Yss236Core::kIdxBOff, XMM0);
                        else
                            emitDualQueueUncond(st, kDualOffIqVal, offIqB, Yss236Core::kIdxOff, XMM0);
                    } else {
                        em.mulpdRip(XMM0, kPool16);
                        emitFloorPd(XMM0);
                        emitDualQueueUncond(st, kDualOffIqVal, offIqB, Yss236Core::kIdxOff, XMM0);
                    }
                }

                if (isCmp) {
                    if (isCls23Cmp) {
                        em.mov32(RCX, RDX);
                        em.and32Imm(RCX, 1u);
                        em.store8(RBX, offOvf, RCX);
                        em.shr32Imm(RDX, 1u);
                        em.and32Imm(RDX, 1u);
                        em.store8(R14, offOvf, RDX);
                    }
                    em.movapdReg(XMM2, XMM9);
                    em.cmppdReg(XMM2, XMM1, 1u); // 0.0 < yAcc
                    em.movmskpd(RAX, XMM2);
                    em.movapdReg(XMM3, XMM1);
                    em.cmppdReg(XMM3, XMM9, 1u); // yAcc < 0.0
                    em.movmskpd(RCX, XMM3);

                    em.mov32(R8, RAX);
                    em.mov32(R9, RCX);
                    em.and32Imm(R8, 1u);
                    em.and32Imm(R9, 1u);
                    em.sub32(R8, R9);
                    em.store32(RBX, offFlag, R8);

                    em.shr32Imm(RAX, 1u);
                    em.shr32Imm(RCX, 1u);
                    em.sub32(RAX, RCX);
                    em.store32(R14, offFlag, RAX);
                }
            } else {
                // 6h. Conditional cskipAlu step: stage packed outputs on stack, then commit per unskipped lane
                const int sl = st & 3;
                em.movapdReg(XMM5, XMM0); // preserve [ym0, ym1] in XMM5

                if ((fl & Yss236Core::F_RCOPY) != 0) {
                    em.movsdLoad(XMM2, R12, int32_t(fo.sr) * 8);
                    em.cmpMem8Imm(RBX, offHasX, 0u);
                    const uint32_t jX0 = em.jccShortPlaceholder(0x4u);
                    em.movsdLoad(XMM2, RBX, offX);
                    em.patchRel8(jX0, em.pos());

                    em.movsdLoad(XMM3, R15, int32_t(fo.sr) * 8);
                    em.cmpMem8Imm(R14, offHasX, 0u);
                    const uint32_t jX1 = em.jccShortPlaceholder(0x4u);
                    em.movsdLoad(XMM3, R14, offX);
                    em.patchRel8(jX1, em.pos());

                    em.unpcklpdReg(XMM2, XMM3);
                    if (wi.rqDst != Yss236Core::kRSink)
                        em.movapdStore(RSP, kDualOffRqVal + sl * 16, XMM2);
                } else if (wi.rqDst != Yss236Core::kRSink) {
                    em.movapdStore(RSP, kDualOffRqVal + sl * 16, XMM5);
                }

                if ((fl & Yss236Core::F_DM_POST_R) != 0)
                    em.movapdStore(RSP, kDualOffDqVal + sl * 16, XMM5);

                if ((fl & Yss236Core::F_TW_ALU) != 0) {
                    if (o.tfrac != 0u) {
                        em.movapdReg(XMM0, XMM5);
                        em.mulpdRip(XMM0, (o.idxw2 != 0u) ? kPool16 : kPool256);
                        em.movapdReg(XMM2, XMM0);
                        emitFloorPd(XMM0);
                        em.subpdReg(XMM2, XMM0);
                        em.movapdStore(RSP, kDualOffTqVal + sl * 16, XMM2);
                    } else {
                        em.movapdReg(XMM2, XMM5);
                        em.mulpdRip(XMM2, kPool256);
                        em.minpdRip(XMM2, kPoolPos32767);
                        em.maxpdRip(XMM2, kPoolNeg32768);
                        em.mulpdRip(XMM2, kPoolPosInv32768);
                        em.movapdStore(RSP, kDualOffTqVal + sl * 16, XMM2);
                    }
                } else if (wi.tqDst != Yss236Core::kTSink) {
                    loadPair(XMM2, (Yss236Core::kCoefOff + st) * 8);
                    em.movapdStore(RSP, kDualOffTqVal + sl * 16, XMM2);
                }

                if ((fl & Yss236Core::F_IDX) != 0) {
                    if (o.idxw != 0u) {
                        em.movapdReg(XMM0, XMM1);
                        em.movsdLoad(XMM2, RBX, offIdxScale);
                        em.movhpdLoad(XMM2, R14, offIdxScale);
                        em.mulpdReg(XMM0, XMM2);
                        emitFloorPd(XMM0);
                        if (o.wdata != 0u)
                            em.movapdStore(RSP, kDualOffIbqVal + sl * 16, XMM0);
                        else
                            em.movapdStore(RSP, kDualOffIqVal + sl * 16, XMM0);
                    } else {
                        em.movapdReg(XMM0, XMM5);
                        em.mulpdRip(XMM0, kPool16);
                        emitFloorPd(XMM0);
                        em.movapdStore(RSP, kDualOffIqVal + sl * 16, XMM0);
                    }
                }

                auto emitLaneCondCommit = [&](int lane, uint8_t skipReg, uint8_t coreReg, uint8_t bankReg) {
                    em.cmp32Imm(skipReg, uint32_t(st));
                    const uint32_t jSkipLane = em.jccNearPlaceholder(0xFu); // JG -> skip this lane
                    const int32_t laneOff = lane * 8;

                    if (lane == 0) em.movsdStore(bankReg, Yss236Core::kAccOff * 8, XMM1);
                    else           em.movhpdStore(bankReg, Yss236Core::kAccOff * 8, XMM1);

                    if ((fl & Yss236Core::F_DM_POST_R) != 0) {
                        if (lane == 0) em.movsdStore(bankReg, Yss236Core::kClipAccOff * 8, XMM5);
                        else           em.movhpdStore(bankReg, Yss236Core::kClipAccOff * 8, XMM5);
                    }

                    auto activateQueue = [&](bool active, uint16_t dst, int32_t valBase,
                                             int32_t regBase, int32_t pendBase) {
                        if (!active) return;
                        if (st >= Yss236Core::STEPS - Yss236Core::LAT) {
                            const int32_t pOff = pendBase + sl * kPendStride;
                            em.movsdLoad(XMM0, RSP, valBase + sl * 16 + laneOff);
                            em.storeImm32(coreReg, pOff, dst);
                            em.movsdStore(coreReg, pOff + offPendV, XMM0);
                        } else {
                            em.storeImm32(RSP, regBase + sl * 4, dst);
                        }
                    };
                    activateQueue(wi.rqCond,  wi.rqDst, kDualOffRqVal,  lane == 0 ? kDualOffRqReg0  : kDualOffRqReg1,  offRqB);
                    activateQueue(wi.dqCond,  wi.dqDst, kDualOffDqVal,  lane == 0 ? kDualOffDqReg0  : kDualOffDqReg1,  offDqB);
                    activateQueue(wi.tqCond,  wi.tqDst, kDualOffTqVal,  lane == 0 ? kDualOffTqReg0  : kDualOffTqReg1,  offTqB);
                    activateQueue(wi.iqCond,  Yss236Core::kIdxOff,  kDualOffIqVal,  lane == 0 ? kDualOffIqReg0  : kDualOffIqReg1,  offIqB);
                    activateQueue(wi.ibqCond, Yss236Core::kIdxBOff, kDualOffIbqVal, lane == 0 ? kDualOffIbqReg0 : kDualOffIbqReg1, offIbqB);

                    if (needSaveX) {
                        if (fo.sr == 0u) {
                            em.movsdStore(coreReg, offX, XMM9);
                            em.storeImm8(coreReg, offHasX, 0u);
                        } else {
                            em.movsdLoad(XMM0, bankReg, int32_t(fo.sr) * 8);
                            em.movsdStore(coreReg, offX, XMM0);
                            em.storeImm8(coreReg, offHasX, 1u);
                        }
                    }

                    if (isCmp) {
                        if (isCls23Cmp) {
                            em.mov32(RCX, RDX);
                            if (lane == 1) em.shr32Imm(RCX, 1u);
                            em.and32Imm(RCX, 1u);
                            em.store8(coreReg, offOvf, RCX);
                        }
                        em.movapdReg(XMM0, XMM1);
                        if (lane == 1) em.unpckhpdReg(XMM0, XMM0);
                        em.xor32(RAX, RAX);
                        em.xor32(RCX, RCX);
                        em.ucomisdReg(XMM0, XMM9);
                        em.setaByte(RAX);
                        em.ucomisdReg(XMM9, XMM0);
                        em.setaByte(RCX);
                        em.sub32(RAX, RCX);
                        em.store32(coreReg, offFlag, RAX);
                    }

                    em.patchRel32(jSkipLane, em.pos());
                };

                emitLaneCondCommit(0, RBP, RBX, R12);
                emitLaneCondCommit(1, RSI, R14, R15);
                em.patchRel32(jSkipBoth, em.pos());
            }
        }

        em.store32(RBX, offSkipAlu, RBP);
        em.store32(R14, offSkipAlu, RSI);
#if defined(_WIN32)
        em.movupsLoad(XMM6, RSP, kDualOffWinXmm +  0);
        em.movupsLoad(XMM7, RSP, kDualOffWinXmm + 16);
        em.movupsLoad(XMM8, RSP, kDualOffWinXmm + 32);
        em.movupsLoad(XMM9, RSP, kDualOffWinXmm + 48);
#endif
        em.addRspImm(kDualFrameBytes);
        em.pop64(RSI);
        em.pop64(R15);
        em.pop64(R14);
        em.pop64(R13);
        em.pop64(R12);
        em.pop64(RBP);
        em.pop64(RBX);
        em.ret();
    }

    // 7. Allocate W^X pages (RW -> copy -> RX) and publish to shared process-wide cache
    const size_t codeCap = (em.buf.size() + 4095u) & ~size_t(4095u);
#if defined(_WIN32)
    auto* raw = static_cast<uint8_t*>(VirtualAlloc(nullptr, codeCap, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (raw == nullptr)
        return false;
#else
    void* mapped = mmap(nullptr, codeCap, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mapped == MAP_FAILED)
        return false;
    auto* raw = static_cast<uint8_t*>(mapped);
#endif

    auto compiled = std::make_shared<Yss236JitProgram>();
    compiled->codeBuf = raw;
    compiled->codeCap = codeCap;
    compiled->codeLen = em.pos();
    compiled->keyHash = keyHash;
    compiled->hasMutableRam = core.hasMutableRam;
    std::memcpy(compiled->progSnap, core.prog, sizeof(core.prog));
    std::memcpy(raw, em.buf.data(), em.buf.size());

#if defined(_WIN32)
    DWORD oldProt = 0;
    if (!VirtualProtect(raw, codeCap, PAGE_EXECUTE_READ, &oldProt))
        return false;
    FlushInstructionCache(GetCurrentProcess(), raw, codeCap);
#else
    if (mprotect(raw, codeCap, PROT_READ | PROT_EXEC) != 0)
        return false;
#if defined(__GNUC__) || defined(__clang__)
    __builtin___clear_cache(reinterpret_cast<char*>(raw), reinterpret_cast<char*>(raw + codeCap));
#endif
#endif

    compiled->entryFn = raw + offEntry;
    compiled->dualEntryFn = (!core.hasMutableRam && offDualEntry != 0u) ? (raw + offDualEntry) : nullptr;
    {
        std::lock_guard<std::mutex> lk(jitCacheMutex());
        for (const auto& entry : jitCache()) {
            if (entry->keyHash == keyHash
                && entry->hasMutableRam == core.hasMutableRam
                && std::memcmp(entry->progSnap, core.prog, sizeof(core.prog)) == 0) {
                prog_ = entry;
                return true;
            }
        }
        auto& cache = jitCache();
        if (cache.size() >= 16u)
            cache.erase(cache.begin());
        cache.push_back(compiled);
    }
    prog_ = std::move(compiled);
    return true;
}

void Yss236JitX64::run(Yss236Core& core, const void* memBase) const noexcept {
    using EntryFn = void (*)(Yss236Core*, const void*) noexcept;
    reinterpret_cast<EntryFn>(const_cast<void*>(prog_->entryFn))(&core, memBase);
}

void Yss236JitX64::runDual(Yss236Core& c0, Yss236Core& c1, const void* memBase) const noexcept {
    using DualEntryFn = void (*)(Yss236Core*, Yss236Core*, const void*) noexcept;
    reinterpret_cast<DualEntryFn>(const_cast<void*>(prog_->dualEntryFn))(&c0, &c1, memBase);
}

#else // !OPENAN1X_JIT_X64

struct Yss236JitProgram {};

Yss236JitX64::Yss236JitX64() noexcept = default;
Yss236JitX64::~Yss236JitX64() noexcept = default;
Yss236JitX64::Yss236JitX64(const Yss236JitX64&) noexcept = default;
Yss236JitX64& Yss236JitX64::operator=(const Yss236JitX64&) noexcept = default;
Yss236JitX64::Yss236JitX64(Yss236JitX64&&) noexcept = default;
Yss236JitX64& Yss236JitX64::operator=(Yss236JitX64&&) noexcept = default;
void Yss236JitX64::invalidate() noexcept { attempted_ = false; }
bool Yss236JitX64::canRunDualWith(const Yss236JitX64&) const noexcept { return false; }
bool Yss236JitX64::compile(const Yss236Core&) noexcept { attempted_ = true; return false; }
void Yss236JitX64::run(Yss236Core&, const void*) const noexcept {}
void Yss236JitX64::runDual(Yss236Core&, Yss236Core&, const void*) const noexcept {}

#endif // OPENAN1X_JIT_X64

} // namespace openan1x
