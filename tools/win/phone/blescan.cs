using System;
using System.Collections.Generic;
using System.Threading;
using System.Runtime.InteropServices.WindowsRuntime;
using Windows.Foundation;
using Windows.Devices.Bluetooth.Advertisement;

class P {
    static void Main(string[] a) {
        int secs = a.Length > 0 ? int.Parse(a[0]) : 10;
        var seen = new Dictionary<ulong, short>();
        int n = 0;
        var w = new BluetoothLEAdvertisementWatcher();
        w.ScanningMode = BluetoothLEScanningMode.Active;
        w.Received += (s, e) => { lock (seen) { n++; seen[e.BluetoothAddress] = e.RawSignalStrengthInDBm; } };
        w.Stopped += (s, e) => Console.WriteLine("stopped: " + e.Error);
        w.Start();
        Thread.Sleep(secs * 1000);
        Console.WriteLine("status=" + w.Status + " adverts=" + n + " devices=" + seen.Count);
        short mn = 0, mx = -127; bool any = false;
        lock (seen) foreach (var v in seen.Values) { if (!any || v < mn) mn = v; if (v > mx) mx = v; any = true; }
        if (any) Console.WriteLine("rssi " + mn + ".." + mx + " dBm");
        w.Stop();
    }
}
