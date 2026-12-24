# OpenAM-AN1x changes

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
