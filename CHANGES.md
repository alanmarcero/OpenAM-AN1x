# OpenAM-AN1x changes

## 1.3.1
- Added interactive MIDI Learn across all parameters with top-level `MIDI Learn` and `MIDI Unlearn (CC N)` context-menu actions, a floating editor learn/learned banner with Esc/click cancellation, live hover-bar learn status, DAW transport-stop CC 120-127 learn guarding, and priority CC 0-119 routing (including CC 64) with immediate DSP and UI sync.

## 1.3.0
- Added a clean-room `x86_64` SSE2/SSE4.1 whole-pass native JIT compiler (`Yss236JitX64`) with 2-chip lockstep packed-double (`__m128d`) execution across both `YSS236-F` (`VOP3`) synthesis DSPs, inline `CTL 0x008C` conditional ALU skip, static `LAT=3` pipeline retirement, and a process-wide refcounted W^X code cache (`0.0` ULP bit-exact parity with the portable C++ interpreter).
- Shared a single immutable `256 KB` `float` Mask ROM table across all 6 `VOP3` chips (shrinking active table memory from `2.95 MiB` to `256 KB`), added cycle-exact `H8/3002` event-driven peripheral batching and interrupt-dirty gating, shortened post-voice extra-board FX tail hysteresis, and registered `MultiBoardPool` workers with Windows MMCSS `"Pro Audio"`, cutting real-time CPU load by >3x.

## 1.2.11
- Switched Windows builds to `ClangCL` (`/O2 /clang:-O3`), added `H8/3002` byte-swapped fast-memory pointers and `VOP3` envelope-rate LUTs, parallelized active multi-board blocks via `MultiBoardPool`, and made `getCurrentProgram` and `getProgramName` lock-free.

## 1.2.10
- Displayed the plugin version (`v1.2.10`) cleanly in the bottom-right corner of the hover info bar, clear of hover text and the resize grip.

## 1.2.9
- Raised default polyphony to 30 voices (15 dual-layer/unison voices) by stacking three synchronized 10-voice AN1x hardware boards with least-busy/round-robin voice routing, exact per-note board ownership, sustain-pedal tracking, primary-board routing for Mono/Legato/Arp-Seq patches, and idle gating so silent expansion boards consume ~zero CPU.
- Excluded Python host wrappers (`python`, `python3*`, `pythonw`) from writing the last-session file, and verified the Windows VST3 binary is present and non-empty before `pluginval` and packaging in CI.

## 1.2.8
- Aligned all 64 knob-matrix card and hover readouts with firmware parameter ranges and enum names, and wired knob push-switches plus Shift-latch / right-click Scene and Demo switch combinations.
- Suppressed duplicate `(128)` bank count suffixes in the Patch Browser, scaled overlays down to 65% zoom, and widened the `A>B` toolbar button.
- Direct value entry parses formatted parameter text, async file choosers use `SafePointer`, and resetting to default clears active MIDI CC overrides.

## 1.2.7
- VCO1 (including Sync Saw in algorithms 1 to 3) and VCO2 wrap clamp-0 phase copies and t-register ALU writes at 24-bit register width and gate CTL 0x008C hard-sync skips on overflow alone, removing the half-rate subharmonic an octave below the played note.
- YSS236 M_LFO reads the active page channel directly and VOP3 register 0x25 bit 0x0400 couples each voice's key-pitch smoother into its pitch-bend channel, making LFO1 pitch, filter, amp and PWM depths, LFO2 PWM, per-voice filter key tracking and MIDI pitch bend work.

## 1.2.6
- FACTORY asks before it replaces the 128 voices and patterns in SRAM with the factory set, and a right-click or Alt-click on it does nothing. Before, any click on FACTORY reset SRAM at once.
- A right-click or Alt-click on the MDSP strip or on the EFFECT box of the signal-flow diagram opens the FX parameter menu. Before, it switched the effects on or off.
- A right-click or Alt-click on STORE or TEST does nothing. Before, it started a store job or the diagnostic test mode.
- The LCD shows the small glyphs that the firmware draws, such as the category glyphs beside the voice number.
- Right-click and Alt-click on a toolbar button or the master volume do nothing. Before, they ran the button, moved the volume to the pointer or reset it to 0 dB.
- The panel has the ten parameter UP/DOWN switches under the knob cards. The first press shows a parameter and later presses change it, for the menu that the EDIT ROTARY selects; the parameter names for that menu are printed above the switches.
- The keyboard labels follow the AN1x note names, where middle C (MIDI 60) is C3. They read one octave high.
- Tooltip fixes: the LAYER tooltip lists the six layer modes, the toolbar FX tooltip names the AN1x Visual Editor that the button opens, and the master volume hover no longer offers a Shift fine adjustment that it does not have.
- Panel labels match the hardware: VCO1 and VCO2, YZ and the space symbol on key 8, and ARPEGGIO/SEQ and UTILITY on the EDIT ROTARY.

## 1.2.5
- The Noise mixer channel plays white noise. It played a pitched tone that followed the keyboard.
- The SoftClip safety limiter passes audio below 0.70 x the ceiling unchanged.
- The plugin reports a 130 s tail, which covers the longest amp release through the delay and reverb (it reported 4 s), so offline bounces keep the whole tail.
- Export Voice writes the 1,953-byte user voice frame that the AN1x firmware and the plugin's own import read, and it no longer sends that frame to the hardware MIDI output.
- Voices 001 and 029 of Alan M Bank A are renamed "BA AlwMini" and "BA Mini Rs".
- With no ROM set up, a new instance opens in under a second. The ROM search no longer looks inside subfolders of Downloads or the host application folder; with 176,000 files in Downloads it took about two minutes. The Documents ROM folders and their subfolders are still searched.
- Alt-click opens the parameter menu on the UNISON and ANALOG buttons, as right-click does. The FX button, mod wheel and ribbon also open a parameter menu; a right-click toggled FX or moved the wheel and ribbon.
- Right-click drags and Alt-clicks on the master, control and unison knobs open the menu without turning or resetting the knob.
- The ANALOG unison menu has a Lock / MIDI CC item for the unison model, body and vintage parameters.
- The LIM button colour follows the limiter mode after a click or a state load.
- On/off parameters such as FX ON load as fully on or off from a saved state, even after a host set an in-between value.
- Extended Settings hides the controls that OpenAM-AN1x does not use.
- Standalone crash recovery reads the settings file the app writes.
- pluginval, auval and the VST3 test host no longer write the last-session file.
- The Settings Guide lists the file types that drag and drop imports, and the README lists CLAP among the default formats.
