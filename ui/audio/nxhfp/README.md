# nxhfp: calls and headset microphone over Bluetooth

PortCls WaveRT driver, root\nxhfp. One pair of sound devices per paired headset; Windows' BthHFEnum "HCI bypass" interface opens the call link, nxbt
hands the packets over through `\Callback\NxBtSco`. Build, sign, copy: `bash hb.sh 200`. Log: C:\Windows\Temp\nxhfp.log.
Parameters: Wide (1), MicGain (10 = x1), Merge (1 = report the headset's container, needed for one common output), Trace (0).

## What Windows needs before it joins music and call output (build 26300)
1. **Reference names must stay in memory** (0.1.5). KS keeps the pointers given at registration. With names on the stack the play topology could
   not be opened (error 2, seen with ksd.cs), so the output never appeared and the microphone waited 20 s for it.
2. **Pins must name their signal processing modes** (0.1.6): data range flag KSDATARANGE_ATTRIBUTES + KSATTRIBUTE_LIST, and
   IMiniportAudioSignalProcessing::GetModes (default + raw). Without it AudioEndpointBuilder stops with E_NOINTERFACE and keeps two outputs;
   music then goes nowhere while the microphone is in use.
Afterwards: one output "Headphones", one input "Headset"; Windows moves the output to the call link while the microphone is open.
Volume is separate for music and calls (Windows does that).

How it was found: ETW provider Microsoft.Windows.Audio.EndpointBuilder {0e7e8596-d648-5c94-adbd-3d780faa58e8} (t/aeb4.ps1 + t/evs.py).
"format refused" lines in the log are Windows trying other formats; harmless.
