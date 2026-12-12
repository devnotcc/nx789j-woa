// a2dp <secs> : open Windows' A2DP-sink AudioPlaybackConnection to the first paired source, hold it, log ACL rate
using System;
using System.Threading;
using Microsoft.Win32;
using Windows.Devices.Enumeration;
using Windows.Foundation;
using Windows.Media.Audio;

class P {
    static T W<T>(IAsyncOperation<T> op) {
        while (op.Status == AsyncStatus.Started) Thread.Sleep(50);
        if (op.Status != AsyncStatus.Completed) throw new Exception("async " + op.Status + " 0x" + op.ErrorCode.HResult.ToString("x"));
        return op.GetResults();
    }
    static void WA(IAsyncAction op) {
        while (op.Status == AsyncStatus.Started) Thread.Sleep(50);
        if (op.Status != AsyncStatus.Completed) throw new Exception("async " + op.Status + " 0x" + op.ErrorCode.HResult.ToString("x"));
    }
    static uint Reg(string n) {
        object v = Registry.GetValue(@"HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Services\nxbt\Parameters", n, 0);
        return v == null ? 0 : (uint)(int)v;
    }
    static int Main(string[] a) {
        int secs = a.Length > 0 ? int.Parse(a[0]) : 60;
        var list = W(DeviceInformation.FindAllAsync(AudioPlaybackConnection.GetDeviceSelector()));
        Console.WriteLine("sources: " + list.Count);
        if (list.Count == 0) return 2;
        var d = list[0];
        Console.WriteLine("source: " + d.Name);
        var c = AudioPlaybackConnection.TryCreateFromId(d.Id);
        if (c == null) { Console.WriteLine("TryCreateFromId failed"); return 3; }
        WA(c.StartAsync());
        Console.WriteLine("started, state=" + c.State);
        var r = W(c.OpenAsync());
        Console.WriteLine("open: " + r.Status + " ext=0x" + (r.ExtendedError == null ? "0" : r.ExtendedError.HResult.ToString("x")) + " state=" + c.State);
        Console.Out.Flush();
        uint prevB = Reg("RxBytes"), prevA = Reg("AclDelivered");
        for (int t = 0; t < secs; t += 5) {
            Thread.Sleep(5000);
            uint b = Reg("RxBytes"), ac = Reg("AclDelivered");
            Console.WriteLine(string.Format("t={0,3}s state={1} acl+={2} rx={3:F0} kbit/s drop={4} ovr={5}", t + 5, c.State, ac - prevA, (b - prevB) * 8 / 5000.0, Reg("Dropped"), Reg("Overruns")));
            Console.Out.Flush();
            prevB = b; prevA = ac;
        }
        c.Dispose();
        return 0;
    }
}
