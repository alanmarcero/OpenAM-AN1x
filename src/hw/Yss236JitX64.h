// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <cstdint>
#include <memory>

namespace openan1x {

class Yss236Core;
struct Yss236JitProgram;

// Whole-pass x86_64 SSE2/SSE4.1 native JIT compiler for Yss236Core 512-step microcode.
// Identical 512-step programs share a single process-wide refcounted W^X code buffer
// containing both single-chip scalar-double and 2-chip lockstep packed-double (__m128d) entry points.
class Yss236JitX64 {
public:
    Yss236JitX64() noexcept;
    ~Yss236JitX64() noexcept;

    Yss236JitX64(const Yss236JitX64&) noexcept;
    Yss236JitX64& operator=(const Yss236JitX64&) noexcept;
    Yss236JitX64(Yss236JitX64&&) noexcept;
    Yss236JitX64& operator=(Yss236JitX64&&) noexcept;

    void invalidate() noexcept;

    bool isReady() const noexcept { return prog_ != nullptr; }
    bool wasAttempted() const noexcept { return attempted_; }
    bool canRunDualWith(const Yss236JitX64& other) const noexcept;

    bool compile(const Yss236Core& core) noexcept;
    void run(Yss236Core& core, const void* memBase) const noexcept;
    void runDual(Yss236Core& c0, Yss236Core& c1, const void* memBase) const noexcept;

private:
    std::shared_ptr<const Yss236JitProgram> prog_;
    bool attempted_ = false;
};

} // namespace openan1x
