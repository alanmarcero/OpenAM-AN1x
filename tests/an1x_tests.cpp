#include <algorithm>
/* SPDX-License-Identifier: MPL-2.0 */
#include "hw/AN1xBoard.h"
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <numeric>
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

static int runUnitTestsNoRom() {
    std::printf("=== OpenAN1x Pure C++ Unit Tests (No ROM Required) ===\n");

    // 1. 3-board polyphony routing: 30 simultaneous notes spread 10/10/10 across Boards 0..2 without stealing
    BoardVoiceRouter router;
    std::array<int, BoardVoiceRouter::kTotalVoices> notes30{};
    std::iota(notes30.begin(), notes30.end(), 36);
    std::array<int, BoardVoiceRouter::kTotalVoices> assigned{};
    std::transform(notes30.begin(), notes30.end(), assigned.begin(), [&](int n) {
        return router.allocateNoteOn(0, n, true, false).board;
    });
    check(router.totalActiveNotes() == 30
              && router.boardActiveNotes(0) == 10
              && router.boardActiveNotes(1) == 10
              && router.boardActiveNotes(2) == 10,
          "3-board router allocates 30 simultaneous notes evenly (10/10/10) with zero voice stealing");

    // Re-striking an already held note stays on the owning board without double-counting
    const auto restrike = router.allocateNoteOn(0, 37, true, false);
    check(restrike.board == assigned[1] && restrike.releaseBoard == -1 && router.totalActiveNotes() == 30,
          "Re-striking an active note keeps its owning board and active count unchanged");

    // Note Off routes to the exact owning board for every note
    size_t idx = 0;
    const bool allExactOff = std::all_of(notes30.begin(), notes30.end(), [&](int n) {
        return router.routeNoteOff(0, n) == assigned[idx++];
    });
    check(allExactOff && router.totalActiveNotes() == 0,
          "Note Off routes every note to its exact owning board and clears active counts");

    // 2. Sustain pedal holds notes on their boards across Note Off until pedal release
    router.setSustainPedal(0, true);
    const auto r0 = router.allocateNoteOn(0, 60, true, false);
    const auto r1 = router.allocateNoteOn(0, 64, true, false);
    const auto r2 = router.allocateNoteOn(0, 67, true, false);
    const int off0 = router.routeNoteOff(0, 60);
    const int off1 = router.routeNoteOff(0, 64);
    const int off2 = router.routeNoteOff(0, 67);
    const bool heldDuringSustain = (off0 == r0.board && off1 == r1.board && off2 == r2.board)
                                   && router.totalActiveNotes() == 3;
    router.setSustainPedal(0, false);
    check(heldDuringSustain && router.totalActiveNotes() == 0,
          "Sustain pedal retains board ownership across Note Off and clears on pedal up");

    // 3. Mono/primaryOnly routes exclusively to Board 0 and releases prior extra-board owner if switched
    const auto extraHeld = router.allocateNoteOn(0, 72, true, false);
    const auto extraHeld2 = router.allocateNoteOn(0, 76, true, false);
    const auto switchedMono = router.allocateNoteOn(0, 76, true, true);
    const auto pureMono = router.allocateNoteOn(0, 79, true, true);
    const bool monoOk = (extraHeld.board != extraHeld2.board)
                        && (extraHeld2.board == 0 || switchedMono.releaseBoard == extraHeld2.board)
                        && switchedMono.board == 0 && pureMono.board == 0;
    router.clearAll();
    check(monoOk && router.totalActiveNotes() == 0,
          "Primary-only (Mono/Legato/Arp) routes exclusively to Board 0 and releases prior extra-board owner");

    // 4. AN1xBoard::noteRequiresPrimaryBoard honors Single/Dual/Split Mono/Poly and Arp/Seq bytes
    AN1xBoard sramBoard;
    const uint32_t kSel = uint32_t(AN1xBoard::kEditBufOffset + 0x0Bu);
    const uint32_t kLayer = uint32_t(AN1xBoard::kEditBufOffset + 0x0Cu);
    const uint32_t kSplit = uint32_t(AN1xBoard::kEditBufOffset + 0x12u);
    const uint32_t kArp = uint32_t(AN1xBoard::kEditBufOffset + 0x50u);
    const uint32_t kS1Poly = uint32_t(AN1xBoard::kScene1Offset);
    const uint32_t kS2Poly = uint32_t(AN1xBoard::kScene2Offset);

    sramBoard.writeSram(kSel, 1); sramBoard.writeSram(kLayer, 0); sramBoard.writeSram(kArp, 0);
    sramBoard.writeSram(kS1Poly, 0); sramBoard.writeSram(kS2Poly, 0);
    const bool singlePoly = !sramBoard.noteRequiresPrimaryBoard(60);

    sramBoard.writeSram(kS1Poly, 1);
    const bool singleMono = sramBoard.noteRequiresPrimaryBoard(60);

    sramBoard.writeSram(kLayer, 2); sramBoard.writeSram(kS1Poly, 0); sramBoard.writeSram(kS2Poly, 2);
    const bool dualWithLegato = sramBoard.noteRequiresPrimaryBoard(60);

    sramBoard.writeSram(kS2Poly, 0);
    const bool dualPoly = !sramBoard.noteRequiresPrimaryBoard(60);

    sramBoard.writeSram(kLayer, 4); sramBoard.writeSram(kSplit, 60);
    sramBoard.writeSram(kS1Poly, 2); sramBoard.writeSram(kS2Poly, 0);
    const bool splitLowerMonoUpperPoly = sramBoard.noteRequiresPrimaryBoard(48) && !sramBoard.noteRequiresPrimaryBoard(72);

    sramBoard.writeSram(kLayer, 0); sramBoard.writeSram(kS1Poly, 0); sramBoard.writeSram(kArp, 1);
    const bool arpPrimaryOnly = sramBoard.noteRequiresPrimaryBoard(60);

    check(singlePoly && singleMono && dualWithLegato && dualPoly && splitLowerMonoUpperPoly && arpPrimaryOnly,
          "AN1xBoard::noteRequiresPrimaryBoard respects Single, Dual, Split, Mono/Legato, and Arp/Seq modes");

    std::printf("\n=== Summary:%s (%d failures) ===\n", gFails == 0 ? "ALL PASSED" : "FAILED", gFails);
    return gFails == 0 ? 0 : 1;
}

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "--unit") == 0)
        return runUnitTestsNoRom();

    std::printf("=== OpenAN1x Hardware-Level Emulator Verification Suite ===\n");

    const char* romPath = (argc > 1) ? argv[1] : nullptr;
    if (!romPath) {
        std::printf("Usage: an1x_tests <path-to-AN1x-1.04.BIN> | --unit\n");
        return 1;
    }

    std::vector<uint8_t> romData;
    check(loadFile(romPath, romData), "Loaded AN1x 1.04 ROM file from disk");
    check(romData.size() == AN1xBoard::kRomSize, "ROM size is exactly 1,048,576 bytes (1 MiB)");
    if (gFails) return 1;

    AN1xBoard board;
    check(board.loadRom(romData.data(), romData.size()), "AN1xBoard parsed ROM (auto byte-swap + VOP3 Table Mask ROM)");

    std::printf("\n--- 1. Cold Boot (H8/3002 @ 16 MHz + Dual YSS236 VOP3 @ 44.1 kHz) ---\n");
    static constexpr char kBootSplashBytes[7] = {
        char(0x59), char(0x41), char(0x4D), char(0x41), char(0x48), char(0x41), '\0'
    };
    float l = 0.0f, r = 0.0f;
    bool sawBootSplash = false, sawWelcome = false;
    for (int ms = 1; ms <= 6000; ++ms) {
        for (int s = 0; s < 44; ++s) board.stepSample48k(l, r);
        if (ms == 500) {
            std::string txt = board.getLcdText();
            sawBootSplash = (txt.find(kBootSplashBytes) != std::string::npos);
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

    check(sawBootSplash, "Authentic OS v1.04 cold-boot splash text");
    check(sawWelcome, "Authentic boot splash 'Welcome to AN1x'");
    check(readyLcd.find("Relaxx") != std::string::npos && readyLcd.find("001") != std::string::npos, "Booted to Factory Voice 001 'Relaxx'");
    check(board.getCpu().getUnknownOpCount() == 0, "Zero unknown H8/3002 opcodes");
    check(board.getDualVop3Flag() == 1, "Dual-VOP3 (10-voice) hardware board detected");
    check(board.getVop3(0).isRunning() && board.getVop3(1).isRunning(), "Both YSS236 VOP3 DSPs running");
    check(board.isLedLit(AN1xBoard::LedId::Scene1), "Scene 1 firmware LED illuminated");
    {
        const auto& fx = board.getMdsp().getParams();
        std::printf("  V001 Relaxx FX: rev=(t=%u,lvl=%u,tim=%u) dly=(t=%u,lvl=%u,tim=%u,fb=%u) conn=%u vari=(t=%u,wet=%u)\n",
            fx.revType, fx.revLvl, fx.revTime, fx.delayType, fx.delayLvl, fx.delayTime, fx.delayFb, fx.fxConnect, fx.variType, fx.variWet);
        check(fx.revType == 1 && fx.revLvl == 35 && fx.revTime == 26, "V001 Relaxx Reverb decoded (type=1, lvl=35, time=26)");
        check(fx.delayType == 1 && fx.delayTime == 4349 && fx.delayFb == 131 && fx.fxConnect == 0,
              "V001 Relaxx Delay 14-bit decoded (type=1, time=4349, fb=131, conn=0 seri)");
    }

    std::printf("\n--- 2. MIDI Program Change & Concert-Pitch Verification ---\n");
    const uint8_t pcBrass[2] = { 0xC0, 3 }; // Voice 004 MajorBrass
    board.sendMidiMessage(pcBrass, 2);
    for (int i = 0; i < 18000; ++i) board.stepSample48k(l, r);
    const auto& brassFx = board.getMdsp().getParams();
    std::printf("  After MIDI PC #3: LCD='%s' (FX VariType=%u Wet=%u DelayLvl=%u RevType=%u RevLvl=%u RevTime=%u)\n",
        board.getLcdText().c_str(),
        brassFx.variType, brassFx.variWet, brassFx.delayLvl, brassFx.revType, brassFx.revLvl, brassFx.revTime);
    check(board.getLcdText().find("MajorBrass") != std::string::npos, "MIDI Program Change switched to 'MajorBrass 004'");
    check(brassFx.revType == 0 && brassFx.revLvl == 10 && brassFx.revTime == 27,
          "V004 MajorBrass Reverb decoded (type=0, lvl=10, time=27)");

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
    check(board.getMdsp().getParams().variType == 4 && board.getMdsp().getParams().variWet > 0,
          "V005 Soar Symphonic variation stays active (not gated off by c[0x23]==0)");

    // Check remaining ROM FX decoding samples via MIDI Program Change (V002, V008, V036, V042)
    auto selectVoiceAndStep = [&](uint8_t pc) {
        const uint8_t msg[2] = { 0xC0, pc };
        board.sendMidiMessage(msg, 2);
        for (int k = 0; k < 18000; ++k) board.stepSample48k(l, r);
        return board.getMdsp().getParams();
    };
    {
        const auto v2 = selectVoiceAndStep(1); // V002 Terraform
        check(v2.revType == 1 && v2.revLvl == 30 && v2.revTime == 25,
              "V002 Terraform Reverb decoded (type=1, lvl=30, time=25)");
        const auto v8 = selectVoiceAndStep(7); // V008 MegaDrone
        check(v8.delayType == 0 && v8.delayTime == 6599 && v8.revLvl == 17 && v8.revTime == 56,
              "V008 MegaDrone FX decoded (dlyTime=6599, revLvl=17, revTime=56)");
        const auto v36 = selectVoiceAndStep(35); // V036 Harmosync (Connect=1 para)
        check(v36.fxConnect == 1, "V036 Harmosync Connect=1 (para) decoded from +0x2F");
        const auto v42 = selectVoiceAndStep(41); // V042 Hard Brass (vt=0, P4=258)
        check(v42.variType == 1 && v42.variWet == 64, "V042 Hard Brass Chorus 1 not collapsed to variWet=2");
        selectVoiceAndStep(4); // Return to V005 for subsequent checks
    }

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

    board.setRotaryPosition(1); // COMMON
    for (int k = 0; k < 8000; ++k) board.stepSample48k(l, r);
    board.setPanelSwitch(AN1xBoard::SwitchId::ParamUp1, true);
    for (int k = 0; k < 6000; ++k) board.stepSample48k(l, r);
    board.setPanelSwitch(AN1xBoard::SwitchId::ParamUp1, false);
    for (int k = 0; k < 8000; ++k) board.stepSample48k(l, r);
    const std::string afterParam = board.getLcdText();
    std::printf("  After COMMON + parameter 1 UP: LCD='%s'\n", afterParam.c_str());
    check(afterParam.find("empo") != std::string::npos, "Parameter 1 UP in COMMON shows Tempo (first letter may blink)");

    std::printf("\n--- 5. Factory Diagnostic Test Mode Power-On Combo (0 + - + +) ---\n");
    board.bootDiagnosticMode();
    std::string diagLcd = board.getLcdText();
    std::printf("  Diagnostic Boot LCD='%s'\n", diagLcd.c_str());
    check(diagLcd.find("TEST") != std::string::npos || diagLcd.find("1.04") != std::string::npos ||
          diagLcd.find("Test") != std::string::npos || diagLcd.find(";") != std::string::npos,
        "Power-on switch combo booted AN1x Factory Test Mode");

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

        // Regression AN1X-004 & AN1X-005: YSS236Core clamp0 wrap to M_RESULT / F_TW_ALU, CTL 0x008C m_ovf-only skip,
        // M_LFO direct page addressing, and Vop3Dsp reg 0x25 bit 0x0400 channel coupling.
        {
            const bool kSlowModes[2] = { false, true };
            std::for_each(std::begin(kSlowModes), std::end(kSlowModes), [](bool forceSlow) {
                Yss236Core c;
                std::memset(c.prog, 0, sizeof(c.prog));
                c.prog[0][1] = uint16_t(0x1202u | (forceSlow ? 0x2000u : 0u));
                c.prog[0][2] = uint16_t((6u << 13) | (2u << 7) | 1u);
                c.prog[0][3] = 0x0080u;
                c.prog[0][4] = uint16_t((3u << 14) | (1u << 7) | 1u);
                c.prog[1][1] = 0x8000u;
                c.prog[1][3] = 0x008Cu;
                c.prog[1][4] = 0x0300u;
                c.prog[2][1] = 0x0003u;
                c.prog[2][3] = 0x40C0u;
                c.prog[2][4] = 0x4000u;
                c.setCoef(2, 0x4000u);
                c.prog[471][1] = forceSlow ? 0x2000u : 0u;
                c.prog[471][2] = uint16_t((2u << 13) | (10u << 7));
                c.decodeAll();
                c.reset();

                c.bank_[Yss236Core::kROff + 1] = -40.0;
                c.lfo[13] = -99.0;
                c.lfo[14] = 42.5;
                c.pass();
                check(c.bank_[Yss236Core::kROff + 3] == 0.0,
                      forceSlow ? "YSS236 stepSlow CTL 0x008C skips when m_flag < 0 without m_ovf"
                                : "YSS236 pass() CTL 0x008C skips when m_flag < 0 without m_ovf");
                check(std::fabs(c.bank_[Yss236Core::kMOff + 10] - 42.5) < 1e-9,
                      forceSlow ? "YSS236 stepSlow M_LFO on page 14 reads lfo[14]"
                                : "YSS236 pass() M_LFO on page 14 reads lfo[14]");

                c.bank_[Yss236Core::kROff + 1] = 100.0;
                c.bank_[Yss236Core::kMOff + 1] = 30.0;
                c.pass();
                check(std::fabs(c.bank_[Yss236Core::kMOff + 2] - (-126.0)) < 1e-9 &&
                      std::fabs(c.bank_[Yss236Core::kTOff + 2] - (-126.0 / 128.0)) < 1e-4 &&
                      std::fabs(c.bank_[Yss236Core::kROff + 3] - 64.0) < 1e-9,
                      forceSlow ? "YSS236 stepSlow wraps M_RESULT and F_TW_ALU on clamp0 and runs CTL 0x008C on m_ovf"
                                : "YSS236 pass() wraps M_RESULT and F_TW_ALU on clamp0 and runs CTL 0x008C on m_ovf");
            });

            Vop3Dsp vop;
            vop.reset();
            vop.writeReg(vop3reg::SELECT, 15); vop.writeReg(vop3reg::LFO_DIRECTION, 0x1000u);
            vop.writeReg(vop3reg::SELECT, 0);  vop.writeReg(vop3reg::LFO_WAVE, 0x0400u); vop.writeReg(vop3reg::LFO_DIRECTION, 0x02AAu);
            vop.runSample();
            const double expCh0 = double(0x1000 + 0x02AA) * (Yss236Core::RANGE / 32768.0);
            check(std::fabs(vop.core.lfo[0] - expCh0) < 1e-9,
                  "Vop3Dsp reg 0x25 bit 0x0400 couples channel (n-1)&15 key pitch into channel n bend/tune");
        }

        // Regression AN1x-F2: MdspEffects Variation 6-14, Delay modes 0-4, Reverb 0-7, Connect routing, and EQ biquads
        auto renderImpulse = [&](const MdspEffects::Params& p, int n, bool leftOnly = false) {
            MdspEffects fx;
            fx.setParams(p);
            std::vector<std::pair<float, float>> out(static_cast<size_t>(n));
            for (int i = 0; i < n; ++i) {
                float xL = (i == 0) ? 0.6f : 0.0f;
                float xR = (i == 0 && !leftOnly) ? 0.6f : 0.0f;
                fx.processSample(xL, xR, out[size_t(i)].first, out[size_t(i)].second);
            }
            return out;
        };
        auto renderSine = [&](const MdspEffects::Params& p, double hz, int n) {
            MdspEffects fx;
            fx.setParams(p);
            std::vector<std::pair<float, float>> out(static_cast<size_t>(n));
            for (int i = 0; i < n; ++i) {
                float x = float(0.4 * std::sin(2.0 * 3.14159265358979323846 * hz * double(i) / MdspEffects::kSampleRate));
                fx.processSample(x, x, out[size_t(i)].first, out[size_t(i)].second);
            }
            return out;
        };
        auto maxDiff = [](const std::vector<std::pair<float, float>>& a, const std::vector<std::pair<float, float>>& b) {
            double d = 0.0;
            for (size_t i = 0; i < a.size(); ++i) {
                d = std::max(d, std::max(double(std::fabs(a[i].first - b[i].first)),
                                         double(std::fabs(a[i].second - b[i].second))));
            }
            return d;
        };
        auto rmsTail = [](const std::vector<std::pair<float, float>>& a, size_t start) {
            double s = 0.0;
            for (size_t i = start; i < a.size(); ++i) {
                s += double(a[i].first) * a[i].first + double(a[i].second) * a[i].second;
            }
            return std::sqrt(s / double(2 * (a.size() - start)));
        };

        // (a) Variation algorithms 6..14 distinct & non-passthrough
        MdspEffects::Params vpDry{}; vpDry.enabled = true; vpDry.variType = 0; vpDry.variWet = 0;
        const auto drySig = renderSine(vpDry, 440.0, 4096);
        auto runVari = [&](uint8_t vt, uint16_t p1 = 40, uint16_t p2 = 60, uint16_t p3 = 50, uint16_t p4 = 3, uint16_t p5 = 100) {
            MdspEffects::Params p{}; p.enabled = true; p.variType = vt; p.variWet = 127;
            p.variP1 = p1; p.variP2 = p2; p.variP3 = p3; p.variP4 = p4; p.variP5 = p5;
            return renderSine(p, 440.0, 4096);
        };
        const auto v6 = runVari(6), v7 = runVari(7), v8 = runVari(8, 31, 50);
        const auto v9 = runVari(9, 40, 80, 70), v10 = runVari(10, 2, 2, 20, 4, 100), v11 = runVari(11, 80, 12, 60);
        const auto v12 = runVari(12, 50), v13 = runVari(13, 50), v14 = runVari(14, 50, 0, 44);
        check(maxDiff(v8, drySig) > 0.05 && maxDiff(v9, drySig) > 0.01 &&
              maxDiff(v10, drySig) > 0.01 && maxDiff(v11, drySig) > 0.05,
              "MDSP Variation types 8-11 (Pitch, Exciter, Comp, Wah) are active and non-passthrough");
        check(maxDiff(v6, v7) > 0.02, "MDSP Rotary (7) differs from AutoPan (6)");
        check(maxDiff(v12, v13) > 0.01 && maxDiff(v13, v14) > 0.01 && maxDiff(v12, v14) > 0.01,
              "MDSP Distortion (12), Overdrive (13), and AmpSim (14) are distinct");

        // All variation types remain finite & bounded with extreme uint8/uint16 bytes
        bool allVariFinite = true;
        for (uint8_t vt = 1; vt <= 14; ++vt) {
            MdspEffects fx;
            MdspEffects::Params p{}; p.enabled = true; p.variType = vt; p.variWet = 255;
            p.variP1 = 0xFFFFu; p.variP2 = 0xFFFFu; p.variP3 = 0xFFFFu; p.variP4 = 0xFFFFu; p.variP5 = 0xFFFFu;
            p.variOut = 255; p.delayLvl = 255; p.delayTime = 0xFFFFu; p.delayTimeR = 0xFFFFu; p.delayTimeC = 0xFFFFu;
            p.delayCenterLvl = 255; p.delayFb = 255; p.delayFbR = 255; p.revLvl = 255; p.revTime = 255; p.revType = vt;
            fx.setParams(p);
            for (int i = 0; i < 2048; ++i) {
                float oL = 0.0f, oR = 0.0f;
                fx.processSample((i < 8) ? 0.8f : 0.0f, (i < 8) ? -0.8f : 0.0f, oL, oR);
                if (!std::isfinite(oL) || !std::isfinite(oR) || std::fabs(oL) > 50.0f || std::fabs(oR) > 50.0f) {
                    allVariFinite = false;
                }
            }
        }
        check(allVariFinite, "MDSP all 14 Variation types stay finite and bounded with extreme parameters");

        // (b) Delay modes 0..4 distinct (including LCR C tap and Cross L->R impulse)
        auto runDly = [&](uint8_t dt, bool leftOnly = false) {
            MdspEffects::Params p{}; p.enabled = true; p.delayType = dt; p.delayLvl = 100;
            p.delayTime = 200; p.delayTimeR = 350; p.delayTimeC = 120; p.delayCenterLvl = 80;
            p.delayFb = 140; p.delayFbR = 115;
            if (dt == 4) { p.delayTime = 0; p.delayTimeC = 60; p.delayTimeR = 72; }
            return renderImpulse(p, 24000, leftOnly);
        };
        const auto d0 = runDly(0), d1 = runDly(1), d2 = runDly(2), d3 = runDly(3, true), d4 = runDly(4);
        check(maxDiff(d0, d1) > 0.05 && maxDiff(d1, d2) > 0.005 && maxDiff(d0, d4) > 0.05,
              "MDSP Delay modes 0 (LCR), 1 (L/R), 2 (Echo), and 4 (Tempo) produce distinct responses");
        double d3RightEnergy = 0.0;
        for (size_t i = 2000; i < d3.size(); ++i) d3RightEnergy = std::max(d3RightEnergy, double(std::fabs(d3[i].second)));
        check(d3RightEnergy > 0.01, "MDSP Cross Delay (3) feeds left impulse into right feedback channel");

        // (c) Reverb types 0..7 distinct + Connect 0 (Serial) vs 1 (Parallel) vs 2 (r-off) vs 3 (d-off)
        std::vector<std::vector<std::pair<float, float>>> revIRs(8);
        for (uint8_t rt = 0; rt < 8; ++rt) {
            MdspEffects::Params p{}; p.enabled = true; p.revType = rt; p.revLvl = 90; p.revTime = 30;
            revIRs[rt] = renderImpulse(p, 12000);
        }
        bool revsDistinct = true;
        for (uint8_t a = 0; a < 8; ++a) {
            for (uint8_t b = uint8_t(a + 1); b < 8; ++b) {
                if (maxDiff(revIRs[a], revIRs[b]) < 1e-3) revsDistinct = false;
            }
        }
        check(revsDistinct, "MDSP Reverb types 0..7 all produce distinct impulse responses");

        MdspEffects::Params pDlyOnly{}; pDlyOnly.enabled = true; pDlyOnly.fxConnect = 1;
        pDlyOnly.delayType = 1; pDlyOnly.delayLvl = 100; pDlyOnly.delayTime = 300; pDlyOnly.delayTimeR = 450; pDlyOnly.delayFb = 120;
        MdspEffects::Params pRevOnly{}; pRevOnly.enabled = true; pRevOnly.fxConnect = 1;
        pRevOnly.revType = 0; pRevOnly.revLvl = 90; pRevOnly.revTime = 30;
        MdspEffects::Params pPara = pDlyOnly; pPara.revType = 0; pPara.revLvl = 90; pPara.revTime = 30; pPara.fxConnect = 1;
        MdspEffects::Params pSeri = pPara; pSeri.fxConnect = 0;
        const auto irD = renderImpulse(pDlyOnly, 12000);
        const auto irR = renderImpulse(pRevOnly, 12000);
        const auto irP = renderImpulse(pPara, 12000);
        const auto irS = renderImpulse(pSeri, 12000);
        double paraLeak = 0.0;
        for (size_t i = 0; i < irP.size(); ++i) {
            double dryX = (i == 0) ? 0.6 : 0.0;
            double expL = (irD[i].first - dryX) + (irR[i].first - dryX) + dryX;
            double expR = (irD[i].second - dryX) + (irR[i].second - dryX) + dryX;
            paraLeak = std::max(paraLeak, std::max(std::fabs(irP[i].first - expL), std::fabs(irP[i].second - expR)));
        }
        check(paraLeak < 1e-4, "MDSP Parallel mode (fxConnect=1) has zero delay->reverb bleed");
        const double serDiff = maxDiff(irS, irP);
        std::printf("  MDSP serial vs parallel maxDiff=%.5f (paraLeak=%.6f)\n", serDiff, paraLeak);
        check(serDiff > 0.001, "MDSP Serial mode (fxConnect=0) feeds delay into reverb");
        MdspEffects::Params pROff = pPara; pROff.fxConnect = 2;
        MdspEffects::Params pDOff = pPara; pDOff.fxConnect = 3;
        check(maxDiff(renderImpulse(pROff, 12000), irD) < 1e-5, "MDSP fxConnect=2 (r-off) mutes reverb");
        check(maxDiff(renderImpulse(pDOff, 12000), irR) < 1e-5, "MDSP fxConnect=3 (d-off) mutes delay");

        // (d) EQ frequency & MidQ shift frequency response
        auto measureDb = [&](const MdspEffects::Params& p, double hz) {
            const auto out = renderSine(p, hz, 8192);
            return 20.0 * std::log10(std::max(1e-9, rmsTail(out, 4096) / (0.4 / std::sqrt(2.0))));
        };
        MdspEffects::Params eqL1{}; eqL1.enabled = true; eqL1.eqLowFreq = 14; eqL1.eqLowGain = 12; // 100 Hz
        MdspEffects::Params eqL2 = eqL1; eqL2.eqLowFreq = 30; // 630 Hz
        check(measureDb(eqL2, 400.0) - measureDb(eqL1, 400.0) > 4.0, "MDSP EQ LowFreq shifts low-shelf response");
        MdspEffects::Params eqM1{}; eqM1.enabled = true; eqM1.eqMidFreq = 28; eqM1.eqMidGain = 12; eqM1.eqMidQ = 10; // 500 Hz
        MdspEffects::Params eqM2 = eqM1; eqM2.eqMidFreq = 40; // 2 kHz
        MdspEffects::Params eqMQ = eqM1; eqMQ.eqMidQ = 100; // narrow Q=10.0
        check(measureDb(eqM2, 2000.0) - measureDb(eqM1, 2000.0) > 6.0, "MDSP EQ MidFreq shifts peaking band response");
        check(measureDb(eqM1, 750.0) - measureDb(eqMQ, 750.0) > 3.0, "MDSP EQ MidQ narrows peaking bandwidth");
        MdspEffects::Params eqH1{}; eqH1.enabled = true; eqH1.eqHiFreq = 38; eqH1.eqHiGain = 12; // 1.6 kHz
        MdspEffects::Params eqH2 = eqH1; eqH2.eqHiFreq = 54; // 10 kHz
        check(measureDb(eqH1, 3000.0) - measureDb(eqH2, 3000.0) > 4.0, "MDSP EQ HiFreq shifts high-shelf response");

        // Regression AN1x-F3: H83002 pushSci1RxByte() sets SSR1.ORER (0x20) on overrun when SCR1.RE=1
        {
            cpu.reset();
            auto s = cpu.captureState();
            s.sfr[0xBA] = 0x10u; // SCR1.RE = 1
            s.sfr[0xBC] = 0x84u; // SSR1 clear error flags
            cpu.restoreState(s);
            for (int i = 0; i < 260; ++i) cpu.pushSci1RxByte(uint8_t(i & 0x7Fu));
            check((cpu.captureState().sfr[0xBC] & 0x20u) != 0, "H83002 pushSci1RxByte() sets SSR1.ORER on >256 B overrun with RE=1");

            cpu.reset();
            s = cpu.captureState();
            s.sfr[0xBA] = 0x00u; // SCR1.RE = 0
            s.sfr[0xBC] = 0x84u;
            cpu.restoreState(s);
            for (int i = 0; i < 260; ++i) cpu.pushSci1RxByte(uint8_t(i & 0x7Fu));
            check((cpu.captureState().sfr[0xBC] & 0x20u) == 0, "H83002 pushSci1RxByte() does not set ORER when RE=0");
        }

        // Regression AN1x-F3: 1,953-byte AN1x voice bulk dump streamed in 128 B / 50 ms chunks drops 0 bytes
        {
            AN1xBoard syxBoard;
            syxBoard.loadRom(romData.data(), romData.size());
            syxBoard.bootToReady(265000);
            uint8_t voiceRaw[AN1xBoard::kVoiceSramSize]{};
            syxBoard.readFactoryVoice(7, voiceRaw);
            const char* tagName = "ChunkTest ";
            std::memcpy(voiceRaw, tagName, 10);
            std::vector<uint8_t> frame(1953u, 0u);
            frame[0] = 0xF0u; frame[1] = 0x43u; frame[2] = 0x00u; frame[3] = 0x5Cu;
            frame[4] = 0x0Fu; frame[5] = 0x16u; frame[6] = 0x11u; frame[7] = 0x00u; frame[8] = 0x00u;
            std::memcpy(frame.data() + 9u, voiceRaw, 104u);
            for (size_t i = 0; i < 768u; ++i) {
                frame[9u + 104u + 2u * i]      = uint8_t((voiceRaw[104u + i] >> 7) & 1u);
                frame[9u + 104u + 2u * i + 1u] = uint8_t(voiceRaw[104u + i] & 0x7Fu);
            }
            const size_t s1Wire = 9u + 104u + 768u * 2u;
            std::memcpy(frame.data() + s1Wire, voiceRaw + 0x0368u, AN1xBoard::kSceneSize);
            std::memcpy(frame.data() + s1Wire + AN1xBoard::kSceneSize, voiceRaw + 0x03DCu, AN1xBoard::kSceneSize);
            std::memcpy(frame.data() + s1Wire + 2u * AN1xBoard::kSceneSize, voiceRaw + 0x0450u, AN1xBoard::kStepSeqSize);
            uint32_t sum = 0;
            for (size_t i = 4; i < frame.size() - 2; ++i) sum += frame[i];
            frame[frame.size() - 2] = uint8_t((128u - (sum & 0x7Fu)) & 0x7Fu);
            frame[frame.size() - 1] = 0xF7u;

            float sl = 0.0f, sr = 0.0f;
            for (size_t pos = 0; pos < frame.size(); pos += 128u) {
                const size_t chunk = std::min<size_t>(128u, frame.size() - pos);
                syxBoard.sendMidiMessage(frame.data() + pos, chunk);
                for (int i = 0; i < int(AN1xBoard::kInternalSr * 0.050); ++i) syxBoard.stepSample48k(sl, sr);
            }
            for (int i = 0; i < int(AN1xBoard::kInternalSr * 0.120); ++i) syxBoard.stepSample48k(sl, sr);
            const uint8_t ssr1 = syxBoard.getCpu().captureState().sfr[0xBC];
            const std::string slot0 = syxBoard.getVoiceName(0);
            std::printf("  Chunked 1953 B SysEx -> slot0='%s' SSR1=0x%02X\n", slot0.c_str(), ssr1);
            check((ssr1 & 0x20u) == 0 && slot0.find("ChunkTest") != std::string::npos,
                  "Chunked 1,953 B AN1x SysEx imports into slot 0 with SSR1.ORER=0");
        }

        // Regression AN1x-F4: DC blocker pole 0.9992879 at 44.1 kHz equals 5.00 Hz
        const double dcFc = -AN1xBoard::kInternalSr * std::log(0.9992879) / (2.0 * 3.14159265358979323846);
        check(std::fabs(dcFc - 5.0) < 0.01, "AN1xBoard 5 Hz DC blocker pole matches 44.1 kHz within 0.01 Hz");

        // Regression AN1X-006: the Noise mixer input is white noise, not a copy of the oscillator signal
        {
            AN1xBoard nzBoard;
            nzBoard.loadRom(romData.data(), romData.size());
            nzBoard.bootToReady(265000);
            float nl = 0.0f, nr = 0.0f;
            const auto renderNote = [&](uint8_t program, int samples) {
                for (uint8_t pc : { uint8_t(program ^ 1u), program }) { // another program first, so the voice reloads from SRAM
                    const uint8_t msg[2] = { 0xC0, pc };
                    nzBoard.sendMidiMessage(msg, 2);
                    for (int i = 0; i < 22050; ++i) nzBoard.stepSample48k(nl, nr);
                }
                const uint8_t on[3] = { 0x90, 60, 100 }, off[3] = { 0x80, 60, 0 };
                nzBoard.sendMidiMessage(on, 3);
                std::vector<double> out;
                for (int i = 0; i < samples; ++i) {
                    nzBoard.stepSample48k(nl, nr);
                    out.push_back(double(nl));
                }
                nzBoard.sendMidiMessage(off, 3);
                for (int i = 0; i < 22050; ++i) nzBoard.stepSample48k(nl, nr);
                return out;
            };
            const auto finitePeak = [](const std::vector<double>& x) {
                double peak = 0.0;
                for (double v : x) peak = std::isfinite(v) ? std::max(peak, std::fabs(v)) : 99.0;
                return peak;
            };

            int noisy = 0, sane = 0;
            for (int v = 0; v < 128; ++v) {
                uint8_t raw[AN1xBoard::kVoiceSramSize]{};
                nzBoard.readFactoryVoice(v, raw);
                const int level = std::max(raw[0x0368u + 0x2Cu], raw[0x03DCu + 0x2Cu]);
                if (level == 0) continue;
                ++noisy;
                const double peak = finitePeak(renderNote(uint8_t(v), 22050));
                std::printf("  Factory voice %03d (Noise %d): peak %.3f\n", v + 1, level, peak);
                if (peak > 0.01 && peak < 0.99) ++sane;
            }
            check(noisy > 0 && sane == noisy, "Factory voices that use Noise render finite, below full scale and not silent");

            // Regression AN1X-004 & AN1X-005 on booted ROM (Voice 047 Scene 1, dry)
            nzBoard.setEffectsEnabled(false);
            const uint32_t sc47 = 46u * AN1xBoard::kVoiceSramSize + 0x0368u;
            std::array<uint32_t, AN1xBoard::kSceneSize> scIdx{};
            std::iota(scIdx.begin(), scIdx.end(), 0u);
            std::array<uint8_t, AN1xBoard::kSceneSize> origSc47{};
            std::for_each(scIdx.begin(), scIdx.end(), [&](uint32_t i) { origSc47[i] = nzBoard.readSram(sc47 + i); });
            const auto restoreSc47 = [&]() {
                std::for_each(scIdx.begin(), scIdx.end(), [&](uint32_t i) {
                    nzBoard.writeSram(sc47 + i, nzBoard.read8(0x093F7Cu + i));
                });
                nzBoard.writeSram(sc47 + 0x33u, 127);
                nzBoard.writeSram(sc47 + 0x34u, 0);
                nzBoard.writeSram(sc47 + 0x35u, 1);
                nzBoard.writeSram(sc47 + 0x36u, 0);
            };
            const auto subOctaveDb = [&](const std::vector<double>& noteBuf) {
                const std::vector<double> tail(noteBuf.begin() + 8820, noteBuf.end());
                const double f0  = dftMag(tail, AN1xBoard::kInternalSr, 261.625565);
                const double sub = dftMag(tail, AN1xBoard::kInternalSr, 130.812783);
                return 20.0 * std::log10((sub + 1e-12) / (f0 + 1e-12));
            };

            struct WaveCase { uint8_t alg, w1, w2, l1, l2; const char* label; };
            const WaveCase waveCases[] = {
                { 0, 0, 0, 127, 0, "AN1X-004 VCO1 Alg 0 Saw C4 has no 130.8 Hz octave-low partial" },
                { 0, 1, 0, 127, 0, "AN1X-004 VCO1 Alg 0 Pulse C4 has no 130.8 Hz octave-low partial" },
                { 1, 0, 0, 127, 0, "AN1X-004 VCO1 Alg 1 Sync Saw C4 has no 130.8 Hz octave-low partial" },
                { 0, 0, 1, 0, 127, "AN1X-004 VCO2 Pulse C4 has no 130.8 Hz octave-low partial" },
                { 0, 0, 3, 0, 127, "AN1X-004 VCO2 Mix C4 has no 130.8 Hz octave-low partial" },
            };
            std::for_each(std::begin(waveCases), std::end(waveCases), [&](const WaveCase& wc) {
                restoreSc47();
                nzBoard.writeSram(sc47 + 0x0Fu, wc.alg);
                nzBoard.writeSram(sc47 + 0x17u, wc.w1);
                nzBoard.writeSram(sc47 + 0x20u, wc.w2);
                nzBoard.writeSram(sc47 + 0x29u, wc.l1);
                nzBoard.writeSram(sc47 + 0x2Au, wc.l2);
                const double subDb = subOctaveDb(renderNote(46, 26460));
                std::printf("  %s: sub/f0 = %.1f dB\n", wc.label, subDb);
                check(subDb < -35.0, wc.label);
            });

            restoreSc47();
            nzBoard.writeSram(sc47 + 0x17u, 1);
            nzBoard.writeSram(sc47 + 0x29u, 127);
            nzBoard.writeSram(sc47 + 0x2Au, 0);
            nzBoard.writeSram(sc47 + 0x33u, 82);
            nzBoard.writeSram(sc47 + 0x0Bu, 95);
            nzBoard.writeSram(sc47 + 0x0Eu, 95);
            const auto base47 = renderNote(46, 33075);
            const auto maxAbsDiff = [](const std::vector<double>& a, const std::vector<double>& b) {
                return std::transform_reduce(a.begin() + 4410, a.end(), b.begin() + 4410, 0.0,
                                             [](double x, double y) { return std::max(x, y); },
                                             [](double x, double y) { return std::fabs(x - y); });
            };

            nzBoard.writeSram(sc47 + 0x1Fu, 127);
            const auto pmd47 = renderNote(46, 33075);
            nzBoard.writeSram(sc47 + 0x1Fu, 0);
            nzBoard.writeSram(sc47 + 0x39u, 127);
            const auto fmd47 = renderNote(46, 33075);
            nzBoard.writeSram(sc47 + 0x39u, 64);
            nzBoard.writeSram(sc47 + 0x41u, 127);
            const auto amd47 = renderNote(46, 33075);
            nzBoard.writeSram(sc47 + 0x41u, 64);
            nzBoard.writeSram(sc47 + 0x1Cu, 127);
            nzBoard.writeSram(sc47 + 0x1Du, 4);
            const auto lfo2Pwm47 = renderNote(46, 33075);
            nzBoard.writeSram(sc47 + 0x1Cu, 64);
            nzBoard.writeSram(sc47 + 0x1Du, 0);

            check(maxAbsDiff(pmd47, base47) > 0.05, "AN1X-005 LFO1 Pmod Depth modulates oscillator pitch");
            check(maxAbsDiff(fmd47, base47) > 0.03, "AN1X-005 LFO1 Fmod Depth modulates filter cutoff");
            check(maxAbsDiff(amd47, base47) > 0.05, "AN1X-005 LFO1 Amod Depth modulates amplifier level");
            check(maxAbsDiff(lfo2Pwm47, base47) > 0.03, "AN1X-005 and AN1X-c18 LFO2 PWM modulates pulse width");

            nzBoard.setHostSampleRate(AN1xBoard::kInternalSr);
            const uint8_t pc45[2] = { 0xC0, 45 }, pc46[2] = { 0xC0, 46 };
            const uint8_t pbUp[3] = { 0xE0, 0x7F, 0x7F }, pbCtr[3] = { 0xE0, 0x00, 0x40 };
            const uint8_t on60[3] = { 0x90, 60, 100 }, off60[3] = { 0x80, 60, 0 };
            std::vector<float> tmpL(26460, 0.0f), tmpR(26460, 0.0f);
            nzBoard.sendMidiMessage(pc45, 2);
            nzBoard.renderAudio(tmpL.data(), tmpR.data(), 22050);
            nzBoard.sendMidiMessage(pc46, 2);
            nzBoard.renderAudio(tmpL.data(), tmpR.data(), 22050);
            nzBoard.sendMidiMessage(pbUp, 3);
            nzBoard.renderAudio(tmpL.data(), tmpR.data(), 4410);
            nzBoard.sendMidiMessage(on60, 3);
            nzBoard.renderAudio(tmpL.data(), tmpR.data(), 26460);
            std::vector<double> bentTail(tmpL.begin() + 8820, tmpL.end());
            nzBoard.sendMidiMessage(off60, 3);
            nzBoard.sendMidiMessage(pbCtr, 3);
            nzBoard.renderAudio(tmpL.data(), tmpR.data(), 22050);
            const double mD4 = dftMag(bentTail, AN1xBoard::kInternalSr, 293.664768);
            const double mC4 = dftMag(bentTail, AN1xBoard::kInternalSr, 261.625565);
            check(mD4 > mC4 * 5.0, "AN1X-005 and AN1X-c4 MIDI Pitch Bend +8191 bends C4 up +2 semitones to D4");

            std::for_each(scIdx.begin(), scIdx.end(), [&](uint32_t i) { nzBoard.writeSram(sc47 + i, origSc47[i]); });

            // Voice 047 scene 1 with VCO1 and VCO2 off, Noise 127 and cutoff 127, without effects
            const uint32_t scene = 46u * AN1xBoard::kVoiceSramSize + 0x0368u;
            const std::pair<uint32_t, uint8_t> edits[] = { { 0x29, 0 }, { 0x2A, 0 }, { 0x2C, 127 }, { 0x33, 127 } };
            for (const auto& [offset, value] : edits) nzBoard.writeSram(scene + offset, value);
            nzBoard.setEffectsEnabled(false);
            const auto note = renderNote(46, 66150);
            const std::vector<double> cap(note.begin() + 22050, note.end());
            // Power flatness over 100..8000 Hz is about 0.56 for white noise and near 0 for a pitched tone.
            double logSum = 0.0, sum = 0.0;
            int bins = 0;
            for (double hz = 100.0; hz < 8000.0; hz += 25.0, ++bins) {
                const double p = std::pow(dftMag(cap, AN1xBoard::kInternalSr, hz), 2.0) + 1e-30;
                logSum += std::log(p);
                sum += p;
            }
            const double flatness = std::exp(logSum / bins) / (sum / bins);
            const double peak = finitePeak(cap);
            std::printf("  Noise-only voice 047: power flatness %.3f over 100..8000 Hz, peak %.3f\n", flatness, peak);
            check(flatness > 0.4 && peak > 0.01 && peak < 0.99, "The Noise mixer input renders white noise");
        }

        // 7. Shared 256 KB float Mask ROM & 0.0 ULP bit-exact Dual-JIT (__m128d) vs Single-JIT vs C++ interpreter parity
        {
            AN1xBoard dualJitBoard;
            dualJitBoard.loadRom(romData.data(), romData.size());
            dualJitBoard.bootToReady(265000);
            AN1xBoard singleJitBoard;
            singleJitBoard.cloneFrom(dualJitBoard);
            singleJitBoard.getVop3Mutable(0).core.dualJitEnabled = false;
            singleJitBoard.getVop3Mutable(1).core.dualJitEnabled = false;
            AN1xBoard cppBoard;
            cppBoard.cloneFrom(dualJitBoard);
            cppBoard.getVop3Mutable(0).core.jitEnabled = false;
            cppBoard.getVop3Mutable(1).core.jitEnabled = false;
            cppBoard.getCpuMutable().batchPeripherals = false;

            const auto* romPtr0 = dualJitBoard.getVop3(0).core.maskRom.get();
            const bool sharedRom = (romPtr0 != nullptr)
                && (dualJitBoard.getVop3(1).core.maskRom.get() == romPtr0)
                && (singleJitBoard.getVop3(0).core.maskRom.get() == romPtr0)
                && (cppBoard.getVop3(0).core.maskRom.get() == romPtr0)
                && (cppBoard.getVop3(1).core.maskRom.get() == romPtr0)
                && dualJitBoard.getVop3(0).core.ram.empty()
                && cppBoard.getVop3(0).core.ram.empty();
            check(sharedRom, "All VOP3 chips across cloned boards share one 256 KB Mask ROM table with zero mutable RAM allocation");

            // Exercise multi-voice Sync/FM + Noise + LFO + Pitch Bend + MDSP FX across 44,100 samples
            const uint8_t pcSync[2] = { 0xC0, 35 }; // V036 Harmosync
            dualJitBoard.sendMidiMessage(pcSync, 2);
            singleJitBoard.sendMidiMessage(pcSync, 2);
            cppBoard.sendMidiMessage(pcSync, 2);
            float dl = 0.0f, dr = 0.0f, sl = 0.0f, sr = 0.0f, cl = 0.0f, cr = 0.0f;
            for (int i = 0; i < 18000; ++i) {
                dualJitBoard.stepSample48k(dl, dr);
                singleJitBoard.stepSample48k(sl, sr);
                cppBoard.stepSample48k(cl, cr);
            }
            const uint8_t notes[10] = { 48, 52, 55, 59, 60, 64, 67, 71, 72, 76 };
            for (uint8_t n : notes) {
                const uint8_t on[3] = { 0x90, n, 108 };
                dualJitBoard.sendMidiMessage(on, 3);
                singleJitBoard.sendMidiMessage(on, 3);
                cppBoard.sendMidiMessage(on, 3);
            }
            const uint8_t pb[3] = { 0xE0, 0x20, 0x54 };
            const uint8_t mw[3] = { 0xB0, 1, 96 };
            dualJitBoard.sendMidiMessage(pb, 3); singleJitBoard.sendMidiMessage(pb, 3); cppBoard.sendMidiMessage(pb, 3);
            dualJitBoard.sendMidiMessage(mw, 3); singleJitBoard.sendMidiMessage(mw, 3); cppBoard.sendMidiMessage(mw, 3);

            double maxDualDiff = 0.0;
            double maxSingleDiff = 0.0;
            double maxCoreOutDiff = 0.0;
            double maxPeak = 0.0;
            for (int i = 0; i < 44100; ++i) {
                if (i == 28000) {
                    for (uint8_t n : notes) {
                        const uint8_t off[3] = { 0x80, n, 0 };
                        dualJitBoard.sendMidiMessage(off, 3);
                        singleJitBoard.sendMidiMessage(off, 3);
                        cppBoard.sendMidiMessage(off, 3);
                    }
                }
                dualJitBoard.stepSample48k(dl, dr);
                singleJitBoard.stepSample48k(sl, sr);
                cppBoard.stepSample48k(cl, cr);
                maxPeak = std::max(maxPeak, std::max(double(std::fabs(dl)), double(std::fabs(dr))));
                maxDualDiff = std::max(maxDualDiff,
                    std::max(double(std::fabs(dl - cl)), double(std::fabs(dr - cr))));
                maxSingleDiff = std::max(maxSingleDiff,
                    std::max(double(std::fabs(sl - cl)), double(std::fabs(sr - cr))));
                for (int chip = 0; chip < 2; ++chip) {
                    for (int s = 0; s < Yss236Core::SLOTS_IO; ++s) {
                        maxCoreOutDiff = std::max(maxCoreOutDiff,
                            std::fabs(dualJitBoard.getVop3(chip).core.out[s] - cppBoard.getVop3(chip).core.out[s]));
                        maxCoreOutDiff = std::max(maxCoreOutDiff,
                            std::fabs(singleJitBoard.getVop3(chip).core.out[s] - cppBoard.getVop3(chip).core.out[s]));
                    }
                }
            }
            const auto stDual = dualJitBoard.getCpu().captureState();
            const auto stCpp  = cppBoard.getCpu().captureState();
            const bool cycExact = (stDual.totalCycles == stCpp.totalCycles)
                               && (stDual.pc == stCpp.pc)
                               && (stDual.ccr == stCpp.ccr)
                               && (std::memcmp(stDual.er, stCpp.er, sizeof(stDual.er)) == 0)
                               && (std::memcmp(stDual.ituTcnt, stCpp.ituTcnt, sizeof(stDual.ituTcnt)) == 0)
                               && (std::memcmp(stDual.ituSub, stCpp.ituSub, sizeof(stDual.ituSub)) == 0)
                               && (std::memcmp(stDual.sfr, stCpp.sfr, sizeof(stDual.sfr)) == 0)
                               && (singleJitBoard.getCpu().getTotalCycles() == stCpp.totalCycles);
            std::printf("  Dual-JIT+BatchedH8 vs Single-JIT vs Unbatched-C++ 10v 44.1k: peak=%.4f dualDiff=%.9g singleDiff=%.9g coreOutDiff=%.9g h8Exact=%d\n",
                maxPeak, maxDualDiff, maxSingleDiff, maxCoreOutDiff, cycExact ? 1 : 0);
            check(maxPeak > 0.05 && maxDualDiff == 0.0 && maxSingleDiff == 0.0 && maxCoreOutDiff == 0.0 && cycExact,
                  "Batched H83002 + 2-chip packed Dual-JIT, Single-JIT, and unbatched C++ match bit-for-bit (0.0 ULP & exact H8 state)");
        }
    }

    std::printf("\n=== Summary:%s (%d failures) ===\n", gFails == 0 ? "ALL PASSED" : "FAILED", gFails);
    return gFails == 0 ? 0 : 1;
}
