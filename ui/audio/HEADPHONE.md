# Headphone jack under Windows: facts and plan (2026-12-27, nothing tried yet)

The speakers hang on I2S. The jack is a different path: ADSP → codec DMA → RX macro → SoundWire → WCD939x codec → jack.

| Part | Fact | From |
|---|---|---|
| ADSP graph end | CODEC_DMA-LPAIF_RXTX-RX-0, device key 0xA2000002, stream key 0xA1000001, processing key 0xAC000002 | worked in Debian 11-11 |
| RX macro | 0x06AC0000, clock mux 0x06BEC0D8, clock id 5 | device tree |
| SoundWire controller (RX) | 0x06AD0000, 12 ports, interrupt SPI 0x9B, master id 2 | device tree |
| SoundWire controller (TX, for jack detection and mic) | 0x07630000, SPI 0x2F9 (wake-up 0x311), master id 3 | device tree |
| Codec | WCD939x: RX part address 0E 01170224, TX part 0E 01170223, reset = gpio101 (high = on) | device tree |
| Codec's USB switch | I2C address 0x0E, "wcd939x-i2c". Not needed for the 3.5 mm jack, to be checked | device tree |
| Clocks and power | lpass_core_hw_vote, lpass_audio_hw_vote, rx_mclk2_2x: asked from the ADSP (PRM) | device tree |
| Mixer path "headphones" | RX0/RX1 from AIF1_PB, DEM = CLSH_DSM_OUT, both companders on, both RDAC switches on, digital volume 76 | vendor mixer file |

## Order
1. **Record it in Android** (`jacktrace.sh`, root and wired headphones needed): all codec, macro and SoundWire writes for start, play and stop.
2. Windows, no sound: clock votes, RX macro clock, SoundWire up, codec out of reset, read the codec's id. This is the first real hurdle.
3. Graph with the codec DMA end instead of I2S (`hw.inc` has the rest), silent data, count the pieces.
4. Replay the recorded writes with the volume at the bottom, headphones NOT on anybody's ears.
5. Jack detection through the TX part of the codec, then a second endpoint in nxaudio that takes over when something is plugged in.

Until then: Bluetooth headphones, USB headphones or a USB-C to 3.5 mm adapter with its own sound chip.

**2026-12-30:** the shared part (codec power, reset, SoundWire, codec registers) works for the microphone now, see MICROPHONE.md and nxaudio/mic.inc. Still to do: RX macro + its own SoundWire master, codec headphone path, jack detection.
