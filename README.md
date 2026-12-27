# OpenAM-AN1x

Hardware-level emulator of the 1997 AN1x Virtual Analog Control Synthesizer, built as a VST3, AU, CLAP, LV2, and Standalone synthesizer plugin with JUCE 8. It executes the unmodified 1 MB AN1x v1.04 OS and Preset ROM on a cycle-accurate Hitachi HD6413002 (H8/3002 @ 16 MHz) CPU emulator, driving dual YSS236-F ("VOP3") 512-step VLIW synthesis DSPs at 44,100 Hz per board—stacked across 3 synchronized boards by default for **30-voice polyphony** (15 dual-layer/unison voices, with automatic idle gating and Mono/Legato/Arp-Seq primary-board routing)—alongside the YSS233-F ("MDSP") stereo multi-effects bus, bit-banged HD44780 15-character backlit LCD, 8x8 front-panel switch matrix, firmware LED matrix, 16-channel 10-bit ADC, and 256 KB battery-backed CMOS SRAM.

Unofficial independent hardware preservation project.

![OpenAM-AN1x front panel](docs/screenshots/preview.png)

[Install plugins with OpenVST Manager](https://github.com/alanmarcero/alan-m-OpenVSTManager-releases/releases/latest) | [All plugins at alanmarcero.com/plugins](https://alanmarcero.com/plugins)

## Bring your own ROM

No proprietary ROM files are included in this repository. Supply your own legally dumped 1 MB AN1x v1.04 OS ROM (raw big-endian or 16-bit byte-swapped `.bin`, or a `.zip` archive; byte order is detected automatically):

| File | Description | Size |
|---|---|---|
| `*AN1x*.bin` or `*AN1x*.zip` | AN1x OS v1.04 system and preset ROM | 1,048,576 bytes (1 MB) |

On startup, OpenAM-AN1x automatically searches:

1. Last loaded ROM path saved in settings
2. `<Documents>/OpenAM-AN1x/ROMs/` (and legacy `<Documents>/OpenAN1x/ROMs/`)
3. `<Downloads>/`
4. The plugin/executable directory

You can also click **LOAD ROM** in the top bar or drag and drop a `.bin`, `.zip`, or `.syx` file directly onto the plugin window.

## Bundled presets

OpenAM-AN1x embeds **Alan M Bank A** (128 original patches by Alan Marcero: 100 Phatty + 28 Prophet '08 Stack, encoded as authentic AN1x OS v1.04 SysEx in `presets/Alan_M_AN1x_Bank_A.syx`). On a fresh ROM load (when no saved session or DAW state provides SRAM), it is seeded directly into the 128-voice SRAM bank starting at `001 BA AlwMini`, and it appears as a read-only bank at the top of the Patch Browser. The original 128 factory ROM voices remain available in the read-only **AN1x Factory ROM (128 Voices)** bank or via the **FACTORY** button; selecting a patch from either read-only bank loads only that voice into the edit buffer without overwriting a different SRAM bank (a user-supplied AN1x OS v1.04 ROM must be loaded first). See [presets/README.md](presets/README.md) for the SHA-256 checksum, slot breakdown, and hardware SysEx notes.

## Emulated hardware architecture

| Subsystem | Emulated hardware | Implementation details |
|---|---|---|
| Main CPU | Hitachi `HD6413002` (H8/3002 @ 16.000 MHz, `src/hw/H83002.h/.cpp`) | Complete H8/300H ISA (`8/16/32-bit` ALU, `MULXU`/`DIVXU`, `MOV.B/W/L`, bit ops, `EEPMOV`, 2-level `UE=0` interrupt controller, 1-instruction interrupt inhibition after `LDC`/`ANDC`/`ORC`/`XORC CCR` required by the HI-H8/300H RTOS), 512 B on-chip RAM (`0xFFFD10-0xFFFF0F`), 5-channel 16-bit ITU timers, `SCI1` MIDI UART (31,250 bps), and 10-bit ADC (`0xFFE0-0xFFE9`), executing AN1x v1.04 with zero unknown opcodes. |
| Synthesis DSPs | Dual `YSS236-F` ("VOP3") per board (`0x440000` & `0x480000`, `src/hw/Vop3Dsp.h/.cpp`) | Runs firmware-uploaded 512-step virtual-analog VLIW microcode for 10 voices per board (5 per chip, TDM slots `0, 8, 2, 10`) at `44,100 Hz` (`22.5792 MHz / 512`). Three synchronized boards are stacked by default for **30-voice polyphony** (15 dual-layer voices) with on-demand stepping so idle expansion boards consume negligible CPU. Includes reconstructed 1 Mbit Table Mask ROM (`exp`, doubled `pow2`, `decay`, `sine`, primary + 10 scaled soft `clipper` tables from ROM `0x0E496C`), dual table index registers (`idxA`/`idxB`), 12-bit octave wrapping, signed `W2B1` lookup with fractional `TFRAC` interpolation, `CTL 0x008C` hard-sync conditional ALU skip, `M_LFO` routing, 16 hardware EGs with `IRQ4` completion and `reg 0x22` readback, and portamento/DC pitch smoothers. |
| Multi-effects | `YSS233-F` ("MDSP") (`0x400000`, `src/hw/MdspEffects.h/.cpp`) | Emulates the hardware bus handshake and live-syncs the Voice Common buffer (`0x229100`) to render Variation FX (Chorus 1/2, Flanger, Symphonic, Phaser, Auto Pan, Rotary, Distortion/Overdrive/Amp Sim), Stereo Delay, Reverb, and 3-Band Stereo EQ. |
| Panel, LCD, and I/O | HD44780 15-char LCD, 8x8 switches, LEDs, 16-ch 10-bit ADC (`src/hw/AN1xBoard.h/.cpp`) | Bit-banged 15-character HD44780 LCD, live firmware-driven Scene 1/2 and 8 Knob Group LEDs (`0x23C945-0x23C94C`), 8x8 switch matrix (`0x680000`), and 16-channel muxed 10-bit ADC scanning all 8 Control Matrix knobs, Pitch/Mod wheels, and X/Z Ribbon Controller. Supports Factory Diagnostic Test Mode (`0 + - + +` power-on combo -> `Test Mode V1.04`). |
| NVRAM and MIDI | 256 KB battery-backed CMOS SRAM + `SCI1` MIDI UART | Incoming DAW MIDI and `.syx` banks stream into `SCI1`; all 256 KB of SRAM (128 Voices, 128 Factory & 128 User Step-Seq Patterns, Edit Buffer, System Setup) persist inside DAW projects. |

See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for the reverse-engineered AN1x memory map, YSS236 VOP3 notes, switch/LED/ADC wiring, and NVRAM layout.

## Front panel and controls

- Hardware-authentic 1997 matte slate-blue AN1x enclosure with aspect-ratio-locked window scaling (`75%`, `100%`, `125%`, or corner drag resize).
- Left control matrix featuring the recessed **VOLUME** knob, **SCENE 1 / 2** switches with hardware LEDs plus a one-click **CTRL** Scene Morph trigger (simultaneous Scene 1 + 2 press), and 8 sculpted pointer knobs mounted over their signature 4-color horizontal banded parameter cards (steel-blue `SYNC/FM`, jet-black `PEG/LFO`, `VCO1` & `VCO2`, `VCF` & `MIX/VCF`, `VCA`, and `ASSIGN 1–8`).
- Front-panel **ANALOG UNISON** ensemble module (`UNISON`, `CLASSIC` / `ANALOG 60%` / `ANALOG FULL` circuit selector with right-click ZDF Body Anchor and Vintage Drift menu, `VOICES` 2–12, `DETUNE` 0–50 ct, and `SPREAD` 0–100%).
- Unified matte-black display bezel combining the 4×2 color-coded **KNOB PARAMETER GROUP** switches with an authentic wide-landscape transreflective sage-green 10+5 dot-matrix HD44780 LCD (preserving exact DDRAM spacing and 11-segment Knob Data Graph) and a clickable full-width YSS233 MDSP effects readout bar.
- **PROGRAM CHANGE** 4×3 numeric keypad, 2×2 performance switches (`PORTAMENTO`, silver-cap `LAYER`, `STORE`, `ARPEGGIO/SEQ`), latching 6-position **Edit Rotary** selector (`VOICE SCENE SETUP` through `UTILITY SETUP`), and clickable `VCO -> MIX/VCF -> VCA -> EFFECT` signal-flow schematic.
- Authentic bottom-left sculpted performance bay housing the horizontal recessed **X / Z Ribbon Controller** directly above narrow ribbed cylindrical **Pitch Bend** and **Modulation** wheels, paired with a playable 61-key C1–C6 synthesizer keyboard.
- Slim top studio bar with live Dual-VOP3 oscilloscope, voice activity LEDs, 16-segment stereo L/R peak meters, clickable 128-voice browser with `<` / `>` stepping, **LOAD ROM**, **FACTORY**, **TEST**, **CHORD**, **FX ON**, and **PANIC** (with 30-voice expanded polyphony across 3 stacked boards enabled by default and toggleable in the Visual Editor overlay).

## Building from source

Requires CMake 3.22+ and a C11/C++17 compiler. Formats default to VST3, CLAP and Standalone, plus AU on macOS and LV2 on Linux (`-DOPENAM_BUILD_CLAP=OFF` skips CLAP). JUCE 8.0.9 is fetched from GitHub unless `-DOPENAN1X_JUCE_DIR=/path/to/JUCE` is set.

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

On Windows with LLVM `clang-cl`, Ninja, and `xwin`:

```powershell
.\build.ps1
```

Outputs are written under `build/OpenAN1x_artefacts/Release/` (`VST3/OpenAM-AN1x.vst3`, `CLAP/OpenAM-AN1x.clap`, `AU/OpenAM-AN1x.component` on macOS, `LV2/OpenAM-AN1x.lv2` on Linux, and `Standalone/OpenAM-AN1x`).

### Running tests and snapshot tool

```bash
./build/an1x_preset_tests
./build/an1x_tests /path/to/AN1x-1.04.BIN
./build/OpenAN1xShot_artefacts/Release/OpenAN1xShot docs/screenshots/preview.png 2.0
```

## Credits and license

- Original OpenAM-AN1x code is licensed under the [Mozilla Public License 2.0 (MPL-2.0)](LICENSE).
- The YSS236 ("VOP3") DSP core (`src/hw/Yss236Core.h`, `src/hw/Vop3Dsp.h`, `src/hw/Vop3Dsp.cpp`) derives from [musicastudio/VOP3](https://github.com/musicastudio/VOP3) (BSD-3-Clause), Copyright (c) Wouter van Nifterick, Zhiyuan Wan, and James Hansen, extended with AN1x-specific YSS236 behavior reverse-engineered from the v1.04 OS ROM.
- Panel typography uses Archivo Condensed Bold and Archivo SemiCondensed Bold ([SIL OFL 1.1](fonts/OFL-Archivo.txt)).
