/* SPDX-License-Identifier: MPL-2.0 */
#include "hw/AN1xBoard.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <vector>

using namespace openan1x;

static int gFails = 0;
static void check(bool ok, const char* msg) {
    std::printf("  [%s] %s\n", ok ? " OK " : "FAIL", msg);
    if (!ok) ++gFails;
}

static bool loadFile(const char* path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return false;
    auto sz = f.tellg();
    if (sz <= 0) return false;
    out.resize(size_t(sz));
    f.seekg(0);
    return bool(f.read(reinterpret_cast<char*>(out.data()), sz));
}

static double dftMag(const std::vector<double>& buf, double sr, double freq) {
    double re = 0.0, im = 0.0;
    const double w = 2.0 * 3.14159265358979323846 * freq / sr;
    for (size_t i = 0; i < buf.size(); ++i) {
        re += buf[i] * std::cos(w * double(i));
        im += buf[i] * std::sin(w * double(i));
    }
    return 2.0 * std::hypot(re, im) / double(buf.size());
}

int main(int argc, char** argv) {
    std::printf("=== OpenAN1x Hardware-Level Emulator Verification Suite ===\n");

    const char* romPath = (argc > 1) ? argv[1] : nullptr;
    if (!romPath) {
        std::printf("Usage: an1x_tests <path-to-YAMAHA-AN1x-1.04.BIN>\n");
        return 1;
    }

    std::vector<uint8_t> romData;
    check(loadFile(romPath, romData), "Loaded AN1x 1.04 ROM file from disk");
    check(romData.size() == AN1xBoard::kRomSize, "ROM size is exactly 1,048,576 bytes (1 MiB)");
    if (gFails) return 1;

    AN1xBoard board;
    check(board.loadRom(romData.data(), romData.size()), "AN1xBoard parsed ROM (auto byte-swap + VOP3 Table Mask ROM)");

    std::printf("\n--- 1. Cold Boot (H8/3002 @ 16 MHz + Dual YSS236 VOP3 @ 44.1 kHz) ---\n");
    float l = 0.0f, r = 0.0f;
    bool sawYamaha = false, sawWelcome = false;
    for (int ms = 1; ms <= 6000; ++ms) {
        for (int s = 0; s < 44; ++s) board.stepSample48k(l, r);
        if (ms == 500) {
            std::string txt = board.getLcdText();
            sawYamaha = (txt.find("YAMAHA") != std::string::npos);
            std::printf("  t= 500 ms | LCD='%s'\n", txt.c_str());
        } else if (ms == 3000) {
            std::string txt = board.getLcdText();
            sawWelcome = (txt.find("Welcome") != std::string::npos);
            std::printf("  t=3000 ms | LCD='%s'\n", txt.c_str());
        }
    }
    std::string readyLcd = board.getLcdText();
    std::printf("  t=6000 ms | LCD='%s' | Dual=%u | UnknownOps=%llu | VOP1=%llu VOP2=%llu MDSP=%llu\n",
        readyLcd.c_str(), board.getDualVop3Flag(),
        (unsigned long long)board.getCpu().getUnknownOpCount(),
        (unsigned long long)board.getVop3(0).getWriteCount(),
        (unsigned long long)board.getVop3(1).getWriteCount(),
        (unsigned long long)board.getMdsp().getWriteCount());

    check(sawYamaha, "Authentic boot splash 'YAMAHA 1997'");
    check(sawWelcome, "Authentic boot splash 'Welcome to AN1x'");
    check(readyLcd.find("Relaxx") != std::string::npos && readyLcd.find("001") != std::string::npos, "Booted to Factory Voice 001 'Relaxx'");
    check(board.getCpu().getUnknownOpCount() == 0, "Zero unknown H8/3002 opcodes");
    check(board.getDualVop3Flag() == 1, "Dual-VOP3 (10-voice) hardware board detected");
    check(board.getVop3(0).isRunning() && board.getVop3(1).isRunning(), "Both YSS236 VOP3 DSPs running");
    check(board.isLedLit(AN1xBoard::LedId::Scene1), "Scene 1 firmware LED illuminated");

    std::printf("\n--- 2. MIDI Program Change & Concert-Pitch Verification ---\n");
    const uint8_t pcBrass[2] = { 0xC0, 3 }; // Voice 004 MajorBrass
    board.sendMidiMessage(pcBrass, 2);
    for (int i = 0; i < 18000; ++i) board.stepSample48k(l, r);
    std::printf("  After MIDI PC #3: LCD='%s' (FX VariType=%u Wet=%u DelayLvl=%u RevLvl=%u)\n",
        board.getLcdText().c_str(),
        board.getMdsp().getParams().variType,
        board.getMdsp().getParams().variWet,
        board.getMdsp().getParams().delayLvl,
        board.getMdsp().getParams().revLvl);
    check(board.getLcdText().find("MajorBrass") != std::string::npos, "MIDI Program Change switched to 'MajorBrass 004'");

    board.setEffectsEnabled(false); // Dry VOP3 measurement for crisp DFT pitch check
    for (int note : { 57, 69, 81 }) {
        double expectedHz = 440.0 * std::pow(2.0, (note - 69) / 12.0);
        const uint8_t on[3] = { 0x90, uint8_t(note), 110 };
        board.sendMidiMessage(on, 3);
        std::vector<double> cap;
        double peak = 0.0;
        bool hasNan = false;
        for (int i = 0; i < 20000; ++i) {
            board.stepSample48k(l, r);
            if (!std::isfinite(l) || !std::isfinite(r)) hasNan = true;
            if (std::fabs(l) > peak) peak = std::fabs(l);
            if (i >= 4410 && i < 13230) cap.push_back(double(l));
        }
        const uint8_t off[3] = { 0x80, uint8_t(note), 0 };
        board.sendMidiMessage(off, 3);
        for (int i = 0; i < 12000; ++i) board.stepSample48k(l, r);

        double mFund = dftMag(cap, AN1xBoard::kInternalSr, expectedHz);
        double mOff  = dftMag(cap, AN1xBoard::kInternalSr, expectedHz * 1.15);
        std::printf("  Note %2d (%.1f Hz): peak=%.3f DFT(fund)=%.4f DFT(off)=%.4f\n",
            note, expectedHz, peak, mFund, mOff);
        check(!hasNan && peak > 0.10 && peak < 0.99 && mFund > mOff * 5.0,
            note == 57 ? "A3 (220 Hz) clean concert pitch" :
            (note == 69 ? "A4 (440 Hz) clean concert pitch" : "A5 (880 Hz) clean concert pitch"));
    }
    board.setEffectsEnabled(true);
    {
        const uint8_t on[3] = { 0x90, 84, 100 };
        board.sendMidiMessage(on, 3);
        double meanL = 0.0, meanR = 0.0, dcPk = 0.0;
        for (int i = 0; i < 96000; ++i) {
            board.stepSample48k(l, r);
            if (i >= 72000) {
                meanL += l; meanR += r;
                dcPk = std::max(dcPk, std::max(double(std::fabs(l)), double(std::fabs(r))));
            }
        }
        const uint8_t off[3] = { 0x80, 84, 0 };
        board.sendMidiMessage(off, 3);
        for (int i = 0; i < 12000; ++i) board.stepSample48k(l, r);
        meanL = std::fabs(meanL / 24000.0);
        meanR = std::fabs(meanR / 24000.0);
        std::printf("  MajorBrass note 84 steady peak=%.4f |DC|=(%.5f, %.5f)\n", dcPk, meanL, meanR);
        check(dcPk > 0.02 && std::max(meanL, meanR) < 0.005, "AN1xBoard 5 Hz DC blocker keeps PC 3 steady DC < 0.005");
    }

    std::printf("\n--- 3. 10-Voice Dual-VOP3 Polyphony & Stereo MDSP FX ---\n");
    const uint8_t chord10[10] = { 48, 52, 55, 60, 64, 67, 72, 76, 79, 84 };
    for (int i = 0; i < 10; ++i) {
        const uint8_t on[3] = { 0x90, chord10[i], 100 };
        board.sendMidiMessage(on, 3);
        for (int k = 0; k < 1500; ++k) board.stepSample48k(l, r);
    }
    double pkL = 0.0, pkR = 0.0;
    double stereoDiff = 0.0;
    for (int k = 0; k < 10000; ++k) {
        board.stepSample48k(l, r);
        pkL = std::max(pkL, double(std::fabs(l)));
        pkR = std::max(pkR, double(std::fabs(r)));
        stereoDiff = std::max(stereoDiff, double(std::fabs(l - r)));
    }
    int activeVoices = 0;
    for (int v = 0; v < 10; ++v) {
        if (board.getVoiceLevel(v) > 0.05f) ++activeVoices;
    }
    std::printf("  Active voices = %d/10 | Stereo peak L=%.3f R=%.3f | Stereo FX diff=%.4f\n",
        activeVoices, pkL, pkR, stereoDiff);
    check(activeVoices == 10, "All 10 voices active across Dual VOP3 #1 & #2");
    check(pkL > 0.25 && pkR > 0.25 && stereoDiff > 0.005, "Stereo MDSP FX rendering live stereo image");

    for (int i = 0; i < 10; ++i) {
        const uint8_t off[3] = { 0x80, chord10[i], 0 };
        board.sendMidiMessage(off, 3);
    }
    for (int k = 0; k < 8000; ++k) board.stepSample48k(l, r);

    std::printf("\n--- 4. Front-Panel Hardware Switch Matrix, LEDs & Knob ADC ---\n");
    // Press PgInc (+) -> should advance Voice 004 -> Voice 005
    board.setPanelSwitch(AN1xBoard::SwitchId::PgInc, true);
    for (int k = 0; k < 6000; ++k) board.stepSample48k(l, r);
    board.setPanelSwitch(AN1xBoard::SwitchId::PgInc, false);
    for (int k = 0; k < 12000; ++k) board.stepSample48k(l, r);
    std::string afterInc = board.getLcdText();
    std::printf("  After PgInc button: LCD='%s' (Voice=%d)\n", afterInc.c_str(), board.getCurrentVoiceNumber() + 1);
    check(board.getCurrentVoiceNumber() == 4, "Hardware PgInc switch advanced Voice 004 -> 005");

    // Press Scene 2 button -> firmware should illuminate Scene 2 LED!
    board.setPanelSwitch(AN1xBoard::SwitchId::Scene2, true);
    for (int k = 0; k < 6000; ++k) board.stepSample48k(l, r);
    board.setPanelSwitch(AN1xBoard::SwitchId::Scene2, false);
    for (int k = 0; k < 8000; ++k) board.stepSample48k(l, r);
    std::printf("  After Scene2 button: Scene1LED=%d Scene2LED=%d LCD='%s'\n",
        board.isLedLit(AN1xBoard::LedId::Scene1) ? 1 : 0,
        board.isLedLit(AN1xBoard::LedId::Scene2) ? 1 : 0,
        board.getLcdText().c_str());
    check(board.isLedLit(AN1xBoard::LedId::Scene2), "Hardware Scene 2 switch lit firmware Scene 2 LED");

    // Turn Knob 1 ADC smoothly (2 steps to engage AN1x firmware anti-jitter latch @0x23492F) -> LCD updates!
    board.setKnob(0, 0.72f);
    for (int k = 0; k < 6000; ++k) board.stepSample48k(l, r);
    board.setKnob(0, 0.90f);
    for (int k = 0; k < 8000; ++k) board.stepSample48k(l, r);
    std::string afterKnob = board.getLcdText();
    std::printf("  After Knob 1 turn (0.50->0.72->0.90): LCD='%s'\n", afterKnob.c_str());
    check(afterKnob != afterInc, "Hardware Knob 1 10-bit ADC updated AN1x OS parameter & LCD");

    std::printf("\n--- 5. Factory Diagnostic Test Mode Power-On Combo (0 + - + +) ---\n");
    board.bootDiagnosticMode();
    std::string diagLcd = board.getLcdText();
    std::printf("  Diagnostic Boot LCD='%s'\n", diagLcd.c_str());
    check(diagLcd.find("TEST") != std::string::npos || diagLcd.find("1.04") != std::string::npos ||
          diagLcd.find("Test") != std::string::npos || diagLcd.find(";") != std::string::npos,
        "Power-on switch combo booted Yamaha AN1x Factory Test Mode");

    // 6. Regression checks: MDSP uint8 overflow stability & renderAudio null/zero guards
    {
        MdspEffects fx;
        MdspEffects::Params ep{};
        ep.enabled = true;
        ep.revLvl = 255; ep.revTime = 255;
        ep.delayLvl = 255; ep.delayTime = 255; ep.delayFb = 255;
        ep.variType = 1; ep.variWet = 255; ep.variP1 = 255; ep.variP2 = 255;
        fx.setParams(ep);
        bool ok = true;
        for (int i = 0; i < 8000; ++i) {
            float oL = 0.0f, oR = 0.0f;
            fx.processSample((i < 16) ? 0.5f : 0.0f, (i < 16) ? -0.5f : 0.0f, oL, oR);
            if (!std::isfinite(oL) || !std::isfinite(oR) || std::fabs(oL) > 50.0f) ok = false;
        }
        check(ok, "MDSP stays finite and bounded when SRAM FX bytes are 0xFF");
        fx.clearAudioState();
        float clrPk = 0.0f;
        for (int i = 0; i < 1024; ++i) {
            float oL = 0.0f, oR = 0.0f;
            fx.processSample(0.0f, 0.0f, oL, oR);
            clrPk = std::max(clrPk, std::max(std::fabs(oL), std::fabs(oR)));
        }
        check(clrPk == 0.0f && fx.getParams().revLvl == 255, "MDSP clearAudioState() silences reverb/delay tails without clearing params");
        board.renderAudio(nullptr, nullptr, 0);
        board.renderAudio(nullptr, nullptr, 64);

        // Regression: H83002 DIVXS.W INT32_MIN/-1 must not trap, and Z=1 iff divisor==0
        struct FlatBus : openan1x::H8Bus {
            uint8_t m[65536]{};
            uint8_t read8(uint32_t a) override { return m[a & 0xFFFFu]; }
            void write8(uint32_t a, uint8_t v) override { m[a & 0xFFFFu] = v; }
        } fb;
        fb.m[0x1000] = 0x01; fb.m[0x1001] = 0xD0; fb.m[0x1002] = 0x53; fb.m[0x1003] = 0x10; // DIVXS.W R1, ER0
        openan1x::H83002 cpu(fb);
        cpu.reset();
        auto st = cpu.captureState();
        st.pc = 0x1000; st.er[0] = 0x80000000u; st.er[1] = 0xFFFFu; st.ccr = 0xC0;
        cpu.restoreState(st);
        cpu.step();
        check((cpu.getCcr() & openan1x::H83002::kFlagZ) == 0, "DIVXS.W INT32_MIN/-1 completes without crash and Z=0");
        st.pc = 0x1000; st.er[0] = 153u; st.er[1] = 0x8000u; st.ccr = 0xC0;
        cpu.restoreState(st);
        cpu.step();
        check((cpu.getCcr() & openan1x::H83002::kFlagZ) == 0 && (cpu.getCcr() & openan1x::H83002::kFlagN) != 0,
              "DIVXS.W q=0 with nonzero negative divisor keeps Z=0, N=1");

        // Regression: H83002 ITU clear-on-compare (CCLR=1/2) suppresses unreachable GRB/GRA match in the same multi-cycle step
        auto runItuCase = [&](uint8_t cclr, uint16_t tcnt, uint16_t gra, uint16_t grb) -> uint8_t {
            cpu.reset();
            auto s = cpu.captureState();
            s.pc = 0x1000; s.er[0] = 100u; s.er[1] = 7u; s.ccr = 0xC0; // DIVXS.W (~16+ cycles)
            s.sfr[0x60] = 0x01; // TSTR: enable ITU0
            s.sfr[0x64] = uint8_t((cclr & 3u) << 5); // TCR0: prescaler /1
            s.sfr[0x67] = 0xF8; // TSR0: clear IMFA/IMFB/OVF
            s.ituTcnt[0] = tcnt; s.ituGra[0] = gra; s.ituGrb[0] = grb; s.ituSub[0] = 0;
            cpu.restoreState(s);
            cpu.step();
            return uint8_t(cpu.captureState().sfr[0x67] & 0x07u);
        };
        check(runItuCase(1, 0, 5, 10) == 0x01u, "ITU CCLR=1 (GRA=5, GRB=10) sets IMFA only, not unreachable IMFB");
        check(runItuCase(2, 0, 10, 5) == 0x02u, "ITU CCLR=2 (GRA=10, GRB=5) sets IMFB only, not unreachable IMFA");
        check(runItuCase(1, 3, 5, 1)  == 0x03u, "ITU CCLR=1 (TCNT=3, GRA=5, GRB=1) still sets IMFB after clearing to 0");
        check(runItuCase(1, 0xFFFEu, 5, 10) == 0x05u, "ITU CCLR=1 wrap past 0xFFFF before GRA=5 still sets OVF and IMFA");

        // Regression: YSS236Core fast-path clears m_ovf on class 2/3 compare when clamp != 0 (matches stepSlow)
        Yss236Core yss;
        std::memset(yss.prog, 0, sizeof(yss.prog));
        // step 0: mmode=2 (w4[15:14]), clamp=1 (w3[15:14]), asel=A_NONE=3 (w3[7:6]), cmp=1 (w2[0])
        yss.prog[0][2] = 0x0001u;
        yss.prog[0][3] = 0x40C0u;
        yss.prog[0][4] = 0x8000u;
        yss.decodeAll();
        yss.reset();
        yss.m_ovf = true;
        yss.pass();
        check(!yss.m_ovf, "YSS236Core pass() clears stale m_ovf on class 2/3 cmp with clamp != 0");
        // Verify m_ovf IS set when clamp == 0 and yRaw overflows RANGE (128.0)
        // step 0: mmode=2, sr=1 (w4[13:7]), clamp=0, shift=1 (w3[13:12], RSCALE=2), asel=A_R=1 (w3[7:6]), cmp=1
        yss.prog[0][2] = 0x0001u;
        yss.prog[0][3] = 0x1040u;
        yss.prog[0][4] = 0x8080u;
        yss.decodeAll();
        yss.reset();
        yss.r[1] = 100.0;
        yss.bank_[Yss236Core::kROff + 1] = 100.0;
        yss.pass();
        check(yss.m_ovf, "YSS236Core pass() still sets m_ovf on class 2/3 cmp with clamp == 0 overflow");
    }

    std::printf("\n=== Summary: %s (%d failures) ===\n", gFails == 0 ? "ALL PASSED" : "FAILED", gFails);
    return gFails == 0 ? 0 : 1;
}
