# Microphone under Windows (works since 2026-12-30, nxaudio 0.3.1)

Built-in microphone 1 (Android's "handset-mic", analog AMIC1): WCD939x codec ADC1 -> SoundWire (codec port 1 -> master port 3, channel 1,
4.8 MHz, data line 1) -> TX macro decimator 2 (SWR_MIC4) -> codec DMA TX 3 -> ADSP graph -> RAM -> Windows ("Microphone (NX789J Audio)", 48 kHz, 16 bit, mono).
Code: nxaudio/mic.inc (hardware), nxaudio.cpp (Windows side). Step tester: nxmic/ + mic.sh. Values under Services\nxaudio\Parameters: Mic 0 = no microphone, MicVol (dB, 24), MicGain (12).

| Fact | Value |
|---|---|
| Supplies, only while recording (+1 s) | ldoi2 1.2 V, bobb1 3.296 V. bobb1's enable reads back 0 even right after switching it on; sound comes anyway |
| Power requests | apps RSC slot 1 (0x16520000+0xD00+0x2A0); nxclk uses slot 0; interrupt clear is shared at +0xD08 |
| Votes / clocks (PRM) | core 1 + 2, clocks 0x30C and 0x307 at 19.2 MHz |
| Codec DMA | lpaif 1, interface 4, **channel mask 4** (= decimator 2). Mask 1, or interface 1 or 3: the graph starts but no data comes. Interface 5 with mask 4 delivered pieces too (content not checked, not used) |
| Pieces | 5 ms = 480 bytes; read command 0x0400100B, answer 0x05001005 |

**Trap:** never read a regulator at offset +12 (or any but +0, +4, +8): the power firmware never answers and ALL requests of the system side hang until a restart (happened 2026-12-30; rpmh.py refuses it now).

Tested: 8 recordings in 5 formats, on/off repeatedly, together with the (muted) speaker stream: 0 wrong pieces, longest wait 18-24 ms of 40; after a normal restart; the 1.2 V supply is off afterwards (the 3.3 V one cannot be told from its read-back).
A voice sounds good with MicVol 24 (one person, one phone).
NOT tested: standby while or before recording, long recordings, calls (echo: there is no echo cancelling or noise reduction), louder speaker sound at the same time.
Not built: microphone 3 (Android's "speaker-mic", ADC2) for stereo or noise reduction, headset microphone.

For the headphone jack this proves the shared part: codec power, reset, SoundWire master bring-up and register access.
