# OpenAN1x

A hardware-level emulator for the **Yamaha AN1x** (1997) 10-voice Virtual Analog Control Synthesizer, built as a **VST3 / AU / LV2 / Standalone** synthesizer plugin with JUCE 8.

OpenAN1x executes the real **Yamaha AN1x v1.04 1 MB OS & Preset ROM** unmodified on a cycle-accurate **Hitachi HD6413002 (H8/3002 @ 16 MHz)** CPU emulator, driving **dual Yamaha YSS236-F ("VOP3")** 512-step VLIW synthesis DSPs at the native **44,100 Hz** master clock (`22.5792 MHz / 512`), the **Yamaha YSS233-F ("MDSP")** stereo multi-effects bus, bit-banged **HD44780** custom 15-character backlit LCD, 8×8 front-panel switch matrix, live firmware LED matrix, 16-channel 10-bit ADC (8 Control Matrix knobs, Pitch/Mod wheels, X/Z Ribbon Controller), and 256 KB battery-backed CMOS SRAM.

![OpenAN1x Front Panel](docs/screenshots/preview.png)

## Hardware-Level Emulation

- **Hitachi HD6413002 (H8/3002 @ 16.000 MHz):** Full H8/300H instruction set (`8/16/32-bit` ALU, `MULXU`/`DIVXU`, `MOV.B/W/L`, bit ops, `EEPMOV`, 2-level `UE=0` interrupt controller, and authentic 1-instruction interrupt inhibition after `LDC`/`ANDC`/`ORC`/`XORC CCR` required by Yamaha's HI-H8/300H RTOS), 512 B on-chip RAM (`0xFFFD10–0xFFFF0F`), 5-channel 16-bit ITU timers, SCI1 MIDI UART (`31,250 bps`), and 10-bit ADC (`0xFFE0–0xFFE9`) running the original AN1x v1.04 OS ROM with zero unknown opcodes.
- **Dual Yamaha YSS236-F ("VOP3") VLIW Synthesis DSPs (`0x440000` & `0x480000`):** Runs the real firmware-uploaded 512-step AN1x virtual-analog microcode for all **10 voices** (5 voices per chip, serial TDM output slots `0, 8, 2, 10`) at **44,100 Hz**, including:
  - Reconstructed **AN1x 1 Mbit Table Mask ROM** (`exp`, doubled `pow2`, `decay`, `sine`, primary & 10 scaled soft `clipper` tables from CPU ROM `0x0E496C`)
  - Dual table index registers (`idxA` / `idxB`), 12-bit octave wrapping (`w2[6]`), signed `W2B1` lookup + fractional `TFRAC` linear interpolation, full `t[1..15]` constant-coefficient loads (`w1[12]==0, tn!=0`), `CTL 0x008C` hard-sync conditional ALU skip, `M_LFO` `(page - 1) & 15` slot routing, 16 hardware EGs with `IRQ4` segment completion & `reg 0x22` level readback, and AN1x DC/portamento pitch smoothers (`reg 0x27`/`0x29`/`0x2A`)
- **Yamaha YSS233-F ("MDSP") Stereo Multi-Effects (`0x400000`):** Emulates the hardware bus handshake and live-syncs the active Voice Common buffer (`0x229100`) to render Variation FX (Chorus 1/2, Flanger, Symphonic, Phaser, Auto Pan, Rotary, Distortion/Overdrive/Amp Sim), Stereo Delay, Reverb, and 3-Band Stereo EQ.
- **Authentic Front Panel, Live Visor & Factory Diagnostics:** Brushed electric-cobalt metallic chassis with sculpted graphite side cheeks, 3D fluted rotary knobs paired with an interactive analog signal-flow bar (`LFO/FM -> VCO 1/2 -> MIX -> VCF -> VCA -> MDSP`), unified glossy smoked-acrylic visor housing the bit-banged transreflective 15-character HD44780 backlit lime-chartreuse LCD alongside a live phosphor Dual-VOP3 waveform oscilloscope, 10-voice VOP3-1/2 LED jewels, and 14-segment stereo peak meters, custom photorealistic 3D 61-key keyboard (`C2–C7`), real firmware-driven Scene 1/2 and 8 Knob Group LEDs (`0x23C945–0x23C94C`), exact 8×8 switch matrix (`0x680000`), 16-channel muxed 10-bit ADC (knobs, Pitch/Mod wheels, X/Z ribbon), plus **Factory Diagnostic Test Mode** (`0 + - + +` power-on combo -> `Test Mode V1.04`).
- **Full MIDI, SysEx & DAW State Persistence:** Incoming DAW/keyboard MIDI and `.syx` files stream directly into the H8/3002 `SCI1` UART; all 256 KB of battery-backed SRAM (128 Voices, 128 Factory & 128 User Step-Seq Patterns, Edit Buffer, and System Setup) save and restore cleanly inside DAW projects.

See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for the complete reverse-engineered Yamaha AN1x memory map, YSS236 VOP3 silicon discoveries, switch/LED/ADC wiring, and NVRAM layout.

## ROM Setup (Not Included)

No copyrighted Yamaha ROM files are included in this repository. Provide your own 1 MB **Yamaha AN1x v1.04** OS ROM dump (`1,048,576` bytes, raw big-endian or 16-bit byte-swapped `.bin` or `.zip` archive — byte order is detected automatically):

1. **Auto-discovery:** On launch, OpenAN1x automatically searches `Documents/OpenAN1x/ROMs/`, your `Downloads` folder, and the plugin directory for a valid 1 MB `*AN1x*.bin` or `*AN1x*.zip`.
2. **Manual / Drag & Drop:** Click **LOAD ROM** in the top bar or drag and drop a `.bin`, `.zip`, or `.syx` file directly onto the plugin window.

## Building

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

JUCE 8.0.9 is fetched automatically via CMake `FetchContent` (or pass `-DOPENAN1X_JUCE_DIR=/path/to/JUCE` to use a local checkout). On Windows with LLVM `clang-cl` + `Ninja` + `xwin`, run `.\build.ps1`.

- **Hardware & Audio Verification Suite (19 checks):**
  ```bash
  ./build/an1x_tests /path/to/YAMAHA-AN1x-1.04.BIN
  ```
- **Headless Host Check & HiDPI Screenshot Tool:**
  ```bash
  ./build/OpenAN1xShot_artefacts/Release/OpenAN1xShot docs/screenshots/preview.png 2.0
  ```

Built outputs:
- **Windows:** `build/OpenAN1x_artefacts/Release/VST3/OpenAN1x.vst3` and `Standalone/OpenAN1x.exe`
- **macOS:** `OpenAN1x.vst3`, `OpenAN1x.component` (AU), and `OpenAN1x.app`
- **Linux:** `OpenAN1x.vst3`, `OpenAN1x.lv2`, and `OpenAN1x`

## Credits & Licensing

- OpenAN1x original code is licensed under the [Mozilla Public License 2.0 (MPL-2.0)](LICENSE).
- The Yamaha YSS236 ("VOP3") DSP core (`src/hw/Yss236Core.h`, `src/hw/Vop3Dsp.h`, `src/hw/Vop3Dsp.cpp`) is derived from [`musicastudio/VOP3`](https://github.com/musicastudio/VOP3) (BSD-3-Clause), Copyright (c) Wouter van Nifterick, Zhiyuan Wan, and James Hansen, and extended with AN1x-specific YSS236 silicon behavior reverse-engineered from the AN1x v1.04 OS ROM.

*OpenAN1x is an independent open-source hardware emulation project and is not affiliated with, sponsored by, or endorsed by Yamaha Corporation. "Yamaha" and "AN1x" are trademarks of Yamaha Corporation and are used solely for factual compatibility reference.*
