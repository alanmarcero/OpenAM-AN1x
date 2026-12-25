# OpenAN1x Hardware Architecture & Reverse-Engineering Notes

This document summarizes the AN1x DM-board hardware architecture emulated by OpenAN1x, verified directly against the AN1x v1.04 OS ROM.

## 1. H8/3002 (`HD6413002`, 16.000 MHz) Memory & I/O Map

| Address Range | Device | Details |
|---|---|---|
| `0x000000–0x0FFFFF` | 1 MiB Mask/EPROM | AN1x v1.04 OS, 128 Factory Voices (`0x06CDA0`), 128 Factory Patterns (`0x0918A0`), VOP3 microcode (`0x0D063A`, init `0x0D2058`), VOP3 Mask ROM table copy (`0x0E496C`). Auto-handles 16-bit byte-swapped dumps (`00 00 D8 09` vs `00 00 09 D8`). |
| `0x200000–0x23FFFF` | 256 KiB Battery-Backed SRAM | User/Factory Voices (`0x200000–0x224AFF`), Factory Patterns (`0x224B00–0x226DFF`), User Patterns (`0x226E00–0x2290FF`), Active Edit Buffer (`0x229100` Common, `0x2297AE` Scene 1, `0x229822` Scene 2, `0x2298FC` StepSeq), System Setup (`0x2298DA` / `0x22AEF8`, NVRAM magic `@0x2298F6 = 0x5A`), RTOS stacks & I/O shadows (`0x22B000–0x23FFFF`). |
| `0x400000–0x40003F` | YSS233-F ("MDSP") | Stereo multi-effects DSP (`0x400005` status poll bits `[4:0] == 0`). |
| `0x440000–0x4400FF` | YSS236-F ("VOP3 #1") | Voices 0–4 (16-bit host registers `reg = (addr & 0xFF) >> 1`). |
| `0x480000–0x4800FF` | YSS236-F ("VOP3 #2") | Voices 5–9 (enabled when Port 9 DR `0xFFD2` bit 2 == 0, setting `@0x23CBC3 = 1`). |
| `0x600000` | PKS 61-Key Scanner | Keyboard scanner shift-register readback (`0xFF` = idle). |
| `0x680000` | Front-Panel Switch Matrix | Active-low 8-bit column readback selected by Port 6 DR (`0xFFCB` bits `[2:0]`). |
| `0xFFFD10–0xFFFF0F` | H8/3002 Internal RAM | 512 B fast on-chip SRAM (interrupt stack, RTOS scratch). |
| `0xFFFF60–0xFFFFFF` | H8/3002 On-Chip SFRs | 5-ch 16-bit ITU timers, SCI1 MIDI UART (`31,250 bps`), 10-bit ADC (`0xFFE0–0xFFE9`), GPIO Ports 4/6/8/9/A/B, Interrupt Controller (`SYSCR UE=0`, `IPRA/IPRB`, `IRQ4` shared by both VOP3 EG engines). |

### Critical H8/300H Silicon Behavior for HI-H8/300H RTOS
- The AN1x OS runs on Hitachi's HI-H8/300H real-time kernel, which unlocks and re-locks interrupts atomically via consecutive `ANDC #0x3F, CCR` (`0x0003A8` / `0x000142`) followed immediately by `ORC #0xC0, CCR`.
- On real H8/300H silicon, interrupts are inhibited for exactly **one instruction** after any `LDC`, `ANDC`, `ORC`, or `XORC` targeting `CCR`. Emulating this inhibition (`inhibitIrq_`) prevents ISR stack corruption during RTOS task context switches.

## 2. Dual YSS236-F ("VOP3") Silicon Findings

Each VOP3 executes a 512-step VLIW microcode pass once per sample at the AN1x master crystal rate of **`44,100 Hz`** (`22.5792 MHz / 512`). Reverse-engineering the AN1x v1.04 synthesis microcode (`0x0D063A`) revealed several AN1x-specific YSS236 hardware behaviors beyond generic effects-mode documentation:

1. **AN1x 1 Mbit Table Mask ROM (`reg 0x05 = 0x0002`):** Reconstructed word-for-word from CPU ROM `0x0E496C`:
   - `0x0000–0x0FFF`: `exp` (4096 words, `[-16384..-32762]`)
   - `0x1000–0x101F`: `pow2` (16 words doubled to 32, `[-1..-32768]`)
   - `0x1020–0x301F`: `decay` (8192 words, anti-aliasing/pitch-tracking rolloff)
   - `0x3020–0x401F`: `sine` (4096 words, full cycle)
   - `0x4020–0x5020`: primary soft `clipper` (4097 words, unity gain `dy/dx = 1.000` at zero, `±18022` saturation, followed by 10 scaled clipper variants).
   - Scaled in full register units (`RANGE / 32768.0 = 128.0 / 32768.0`).
2. **Constant-to-`t`-Register Loads (`w1[12] == 0, tn != 0`):**
   - `w1[11:8]` selects `t[1..15]` (`0` = no write); `w1[12]` selects source (`1` = ALU/fractional write, `0` = constant `s16(coef[st])` load — including on `CTL` steps `053`, `0A0`, `0A8`).
   - Crucial for VCO1/VCO2 pitch scaling (`009`, `0E7`), self-FM feedback anti-chaos filtering (`0A8`, `0B7`, `0C4`, `0D1`, `0DE`, `114`–`136`), VCF resonance (`17B`–`1AC`), and 24 dB/oct 4th-pole coefficients (`1C4`–`1EC`).
3. **Dual Index Registers & Linear Interpolation (`w2[1..6]` + `TFRAC`):**
   - `w2[2]` (`IDXW`) writes `idxA = floor(y * 256)` when `w1[13] == 0`, or `idxB = floor(y * 256)` when `w1[13] == 1` (`pow2` octave index).
   - `w2[1]` (`idxw2`) writes signed 12-bit `idxA = floor(yMod * 16.0)` for `sine` and `clipper`, and pairs with `TFRAC` (`w1[14]`) to store `frac(y * 16.0)` for `MEM=2`/`MEM=4` two-point linear interpolation across the 4097-word soft clipper in the 4-pole ladder VCF.
   - `w2[3]` adds `idxA`, `w2[4]` adds `idxB`, `w2[5]` selects absolute table addressing (`TBL`), and `w2[6]` masks `idxA & 0x0FFF` for `exp`.
4. **Hard-Sync Conditional ALU Skip (`CTL 0x008C`):** Steps `04A..0A8` execute `MEM=2` table transfers normally on `st + 1` while skipping ALU/register writes unless the master oscillator phase wrapped.
5. **Per-Voice Pitch/Portamento Smoothers & `M_LFO` Channel Coupling:**
   - `M_LFO` reads LFO channel `page` directly, matching `M_EG` and `M_SERIAL`.
   - Channels with `reg 0x2A == 0` operate as signed 16-bit DC/portamento pitch targets (`reg 0x27`: `4096` units/octave, `0` = C4; `reg 0x29`: slew rate). Setting `reg 0x25` bit `0x0400` on channels `0, 2, 4, 6, 8` adds key-pitch channel `(n - 1) & 15` (`15, 1, 3, 5, 7`) to per-voice pitch bend and master tune.
6. **5-Voice Serial TDM Output Slots (`st=1FB..1FF`):**
   - `out[0]` = Voice 0 (`m[03]`), `out[8]` = Voice 1 (`m[2E]`), `out[2]` = Voice 2 (`m[1B]`), `out[10]` = Voice 3 + Voice 4 (`m[2F]`). Slots `4` and `12` (`m[07]`) carry aux/LFO2 signals and are excluded from the audio mix.

## 3. Front-Panel Hardware I/O Maps

### LCD (`AN1xLcd`)
Bit-banged HD44780 4-bit interface via Port 9 (`0xFFD2`), Port A (`0xFFD3`), and Port B (`0xFFD6`), displaying 15 visible characters mapped through the firmware address table at `0x0421E4` (`0x80..0x87, 0xC5, 0xC6, 0xC0..0xC4`) plus 8 custom 5×8 CGRAM glyphs (`0x237C80`).

### Switch Matrix (`0x680000` / `0x09B2B2`) & LED Matrix (`0x23C945` / `0x09B349`)
- **Diagnostic Test Mode Power-On Combo (`0x00E838`):** Holding `Ten 0` (`col 3, bit 3`) + `PgDec` (`col 3, bit 7`) + `PgInc` (`col 5, bit 3`) at power-on boots directly into `Test Mode V1.04`.
- **Active-Low Firmware LEDs (`0x23C945..0x23C949`):** `Scene 1` (`+4, bit 4`), `Scene 2` (`+4, bit 0`), `Pitch/LFO` (`+0, bit 4`), `Sync/FM` (`+0, bit 0`), `VCO1` (`+1, bit 0`), `VCO2` (`+1, bit 4`), `Mix/VCF` (`+2, bit 4`), `VCF` (`+2, bit 0`), `VCA` (`+3, bit 0`), `Assign` (`+3, bit 4`).

### 16-Channel Multiplexed 10-Bit ADC (`Port B bit 3` + H8 `AN0–AN7`)
| Channel | Physical Control | Channel | Physical Control |
|---|---|---|---|
| `0` | Ribbon Z (CC 12) | `8` | Control Knob 8 |
| `1` | Ribbon X (CC 13, `>900` = untouched) | `9` | Control Knob 7 |
| `2` | Aftertouch (Channel Pressure) | `10` | Control Knob 6 |
| `3` | Backup Battery (`634` ≈ 3.10 V) | `11` | Control Knob 5 |
| `4` | Foot Volume (CC 7) | `12` | Control Knob 1 |
| `5` | Foot Controller (CC 4) | `13` | Control Knob 2 |
| `6` | Pitch Bend Wheel | `14` | Control Knob 3 |
| `7` | Modulation Wheel (CC 1) | `15` | Control Knob 4 |
