// btpair list [secs]            - discover unpaired BR/EDR + LE devices (names only)
// btpair pair "<name substring>" - pair the first matching device (ConfirmOnly / DisplayPin / ProvidePin 0000)
// btpair paired                  - list paired devices + connection status
using System;
using System.Linq;
using System.Threading;
using System.Collections.Generic;
using Windows.Devices.Enumeration;
using Windows.Devices.Bluetooth;

class P {
    const string Classic = "System.Devices.Aep.ProtocolId:=\"{e0cbf06c-cd8b-4647-bb8a-263b43f0f974}\"";
    const string Le = "System.Devices.Aep.ProtocolId:=\"{bb7bb05e-5972-42b5-94fc-76eaa7084d49}\"";
    static string[] Props = { "System.Devices.Aep.IsPaired", "System.Devices.Aep.IsConnected", "System.Devices.Aep.SignalStrength", "System.Devices.Aep.IsPresent" };

    static List<DeviceInformation> Discover(int secs) {
        var found = new Dictionary<string, DeviceInformation>();
        var ws = new List<DeviceWatcher>();
        foreach (var aqs in new[] { Classic, Le }) {
            var w = DeviceInformation.CreateWatcher(aqs, Props, DeviceInformationKind.AssociationEndpoint);
            w.Added += (s, d) => { lock (found) found[d.Id] = d; };
            w.Updated += (s, u) => { lock (found) { DeviceInformation d; if (found.TryGetValue(u.Id, out d)) d.Update(u); } };
            w.Start(); ws.Add(w);
        }
        Thread.Sleep(secs * 1000);
        foreach (var w in ws) w.Stop();
        lock (found) return found.Values.ToList();
    }

    static T W<T>(Windows.Foundation.IAsyncOperation<T> op) {
        while (op.Status == Windows.Foundation.AsyncStatus.Started) Thread.Sleep(50);
        if (op.Status != Windows.Foundation.AsyncStatus.Completed) throw new Exception("async " + op.Status + " 0x" + op.ErrorCode.HResult.ToString("x"));
        return op.GetResults();
    }
    static string Kind(DeviceInformation d) { return d.Id.StartsWith("BluetoothLE") ? "LE" : "BR"; }
    static object Prop(DeviceInformation d, string k) { object v; return d.Properties.TryGetValue(k, out v) ? v : null; }

    static int Main(string[] a) {
        string cmd = a.Length > 0 ? a[0] : "list";
        if (cmd == "list") {
            int secs = a.Length > 1 ? int.Parse(a[1]) : 15;
            var all = Discover(secs);
            Console.WriteLine("found " + all.Count + " endpoints");
            foreach (var d in all.Where(x => !string.IsNullOrEmpty(x.Name)).OrderBy(x => x.Name))
                Console.WriteLine(string.Format("  [{0}] {1,-32} paired={2} canPair={3} rssi={4}", Kind(d), d.Name, d.Pairing.IsPaired, d.Pairing.CanPair, Prop(d, "System.Devices.Aep.SignalStrength")));
            Console.WriteLine("unnamed: " + all.Count(x => string.IsNullOrEmpty(x.Name)));
            return 0;
        }
        if (cmd == "pair") {
            string want = a[1];
            var all = Discover(a.Length > 2 ? int.Parse(a[2]) : 15);
            var d = all.Where(x => x.Name != null && x.Name.IndexOf(want, StringComparison.OrdinalIgnoreCase) >= 0)
                       .OrderBy(x => Kind(x) == "BR" ? 0 : 1).FirstOrDefault();
            if (d == null) { Console.WriteLine("no device matching '" + want + "'"); return 2; }
            Console.WriteLine("pairing [" + Kind(d) + "] " + d.Name + " canPair=" + d.Pairing.CanPair);
            var cp = d.Pairing.Custom;
            cp.PairingRequested += (s, r) => {
                Console.WriteLine("  ceremony " + r.PairingKind + (string.IsNullOrEmpty(r.Pin) ? "" : " pin=" + r.Pin));
                if (r.PairingKind == DevicePairingKinds.ProvidePin) r.Accept("0000"); else r.Accept();
            };
            var kinds = DevicePairingKinds.ConfirmOnly | DevicePairingKinds.DisplayPin | DevicePairingKinds.ConfirmPinMatch | DevicePairingKinds.ProvidePin;
            var res = W(cp.PairAsync(kinds, DevicePairingProtectionLevel.Default));
            Console.WriteLine("result: " + res.Status + " level=" + res.ProtectionLevelUsed);
            return res.Status == DevicePairingResultStatus.Paired || res.Status == DevicePairingResultStatus.AlreadyPaired ? 0 : 1;
        }
        if (cmd == "paired") {
            foreach (var aqs in new[] { BluetoothDevice.GetDeviceSelectorFromPairingState(true), BluetoothLEDevice.GetDeviceSelectorFromPairingState(true) }) {
                var list = W(DeviceInformation.FindAllAsync(aqs, new[] { "System.Devices.Aep.IsConnected" }));
                foreach (var d in list) Console.WriteLine("  paired: " + d.Name + " connected=" + Prop(d, "System.Devices.Aep.IsConnected"));
            }
            return 0;
        }
        if (cmd == "unpair") {
            string want = a[1];
            foreach (var aqs in new[] { BluetoothDevice.GetDeviceSelectorFromPairingState(true), BluetoothLEDevice.GetDeviceSelectorFromPairingState(true) }) {
                var list = W(DeviceInformation.FindAllAsync(aqs));
                foreach (var d in list.Where(x => x.Name.IndexOf(want, StringComparison.OrdinalIgnoreCase) >= 0))
                    Console.WriteLine("  unpair " + d.Name + ": " + W(d.Pairing.UnpairAsync()).Status);
            }
            return 0;
        }
        return 1;
    }
}
