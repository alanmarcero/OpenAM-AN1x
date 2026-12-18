# OpenAM-AN1x Bundled Presets

## Alan M Bank A

- **File:** `Alan_M_AN1x_Bank_A.syx`
- **Author:** Alan Marcero
- **Size:** 249,984 bytes (128 × 1,953-byte Yamaha AN1x OS v1.04 User Voice Bulk Dump frames)
- **SHA-256:** `4055b99a5f564779e49febdce22556e7cf747d38ef5e29e3c0460dcd0a232d55`
- **Patches:** 128 total (65 Bass, 54 Lead, 9 Pluck)
  - **Slots 001–100 (`0x00`–`0x63`):** 100 Moog Phatty Rev1 patches (single-scene, concert-pitch tuned)
  - **Slots 101–128 (`0x64`–`0x7F`):** 28 Prophet '08 dual-layer Stack patches (dual Scene 1 + Scene 2 where Layer B is audible; 5 stacks with a silent Layer B use single-scene)

## Format and hardware compatibility

Each voice is encoded as an authentic Yamaha AN1x OS v1.04 User Voice Bulk Dump message:

```text
F0 43 00 5C 0F 16 11 <slot> 00 <1,942 data bytes> <checksum> F7
```

- Byte count `0x0F 0x16` (`1,942` wire bytes): 104-byte Common (with 10-character ASCII voice name at bytes `9..18`), 1,536-byte Free EG (`msb_lsb7` pairs, 768 bytes in SRAM), 116-byte Scene 1, 116-byte Scene 2, and 70-byte Step Sequencer.
- Checksum covers the byte count, address, and data bytes (`frame[4..1950]`): `(128 - (sum & 0x7F)) & 0x7F`.
- Pitches, filter scaling, envelopes, and modulation routes are authored strictly for authentic Yamaha AN1x OS v1.04 behavior with no emulator-specific workarounds baked into the SysEx.
- To send `Alan_M_AN1x_Bank_A.syx` to real Yamaha AN1x hardware, set Device No. to `1` (or `all`), disable memory/bulk protect if applicable, and transmit with at least a `250 ms` pause between messages.

## Usage in OpenAM-AN1x

`Alan_M_AN1x_Bank_A.syx` is embedded into OpenAM-AN1x at build time, seeded into the 128-voice SRAM bank on a fresh ROM load (starting at `001 BA AlwsMog`, unless restored session or DAW state provides SRAM), and listed as the read-only **Alan M Bank A** bank at the top of the Patch Browser. A user-supplied 1 MB Yamaha AN1x OS v1.04 ROM is still required to load and play voices. The 128 Yamaha factory ROM voices remain available in the read-only **AN1x Factory ROM (128 Voices)** bank and via **FACTORY** reset; clicking a patch from either read-only bank loads only that single voice into the active edit buffer without overwriting a different 128-voice SRAM bank.

## Notice

These patches are original works authored and translated by Alan Marcero. No proprietary Yamaha ROMs, factory firmware, or copyrighted Yamaha voice data are included.
