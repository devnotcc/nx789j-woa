// nxlink: USB device-mode link for the NX789J under Windows (phone side). Build on the phone with the in-box
// .NET Framework compiler (see install.ps1). Runs as the "nxlink" service (LocalSystem), or "nxlink.exe run" in a console.
//
// 1. Role: nxucm (UcmCx connector driver) records the USB-C partner in Services\nxucm\Parameters. URS does not take
//    role events from UcmCx on this platform, so we set the controller's RoleSwitchMode ourselves (1 = host,
//    2 = function) and restart ACPI\QCOM0C8B\0 when it has to change (PC attached -> function, anything else -> host).
// 2. Link: in function mode the GenericUsbFn interface ({6D1E0B9A-...}, two bulk pipes) shows up; we activate the bus
//    and multiplex TCP connections to 127.0.0.1 over it. Frame = type u8, chan u8, len u16 LE, payload.
//    HELLO(4) resets all channels; OPEN(1) payload = target port u16 LE (PC -> phone); DATA(2); CLOSE(3).
using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.ServiceProcess;
using System.Threading;
using Microsoft.Win32;

static class Native
{
    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode)]
    public static extern int CM_Get_Device_Interface_List_SizeW(out int len, ref Guid g, IntPtr dev, int flags);
    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode)]
    public static extern int CM_Get_Device_Interface_ListW(ref Guid g, IntPtr dev, char[] buf, int len, int flags);
    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    public static extern IntPtr CreateFileW(string name, uint access, uint share, IntPtr sa, uint disp, uint flags, IntPtr tmpl);
    [DllImport("kernel32.dll", SetLastError = true)]
    public static extern bool DeviceIoControl(IntPtr h, uint code, IntPtr inb, int inl, IntPtr outb, int outl, out int ret, IntPtr ov);
    [DllImport("kernel32.dll", SetLastError = true)]
    public static extern bool GetOverlappedResult(IntPtr h, IntPtr ov, out int ret, bool wait);
    [DllImport("kernel32.dll", SetLastError = true)]
    public static extern bool CancelIoEx(IntPtr h, IntPtr ov);
    [DllImport("kernel32.dll")]
    public static extern bool CloseHandle(IntPtr h);
    [DllImport("kernel32.dll")]
    public static extern IntPtr CreateEventW(IntPtr sa, bool manual, bool init, IntPtr name);
    public static readonly IntPtr Invalid = new IntPtr(-1);
    public delegate int CmNotifyCb(IntPtr hNotify, IntPtr ctx, int action, IntPtr data, int size);
    [DllImport("cfgmgr32.dll")]
    public static extern int CM_Register_Notification(IntPtr filter, IntPtr ctx, CmNotifyCb cb, out IntPtr hNotify);
    [DllImport("cfgmgr32.dll")]
    public static extern int CM_Unregister_Notification(IntPtr hNotify);
}

// one overlapped DeviceIoControl at a time per instance (each thread owns its own Io)
sealed class Io : IDisposable
{
    readonly IntPtr h, ov, ev;
    public readonly IntPtr Buf, In;
    public readonly int Size;
    public Io(IntPtr handle, int size)
    {
        h = handle; Size = size;
        ov = Marshal.AllocHGlobal(64);
        ev = Native.CreateEventW(IntPtr.Zero, true, false, IntPtr.Zero);
        Buf = Marshal.AllocHGlobal(size);
        In = Marshal.AllocHGlobal(16);
    }
    // returns bytes transferred, -1 on error/cancel
    public int Call(uint code, int inLen, int outLen)
    {
        for (int i = 0; i < 64; i += 8) Marshal.WriteInt64(ov, i, 0);
        Marshal.WriteIntPtr(ov, 24, ev);   // OVERLAPPED.hEvent (Internal, InternalHigh, Offset/OffsetHigh, hEvent)
        int n;
        if (!Native.DeviceIoControl(h, code, inLen > 0 ? In : IntPtr.Zero, inLen, outLen > 0 ? Buf : IntPtr.Zero, outLen, out n, ov)) {
            if (Marshal.GetLastWin32Error() != 997) return -1;   // ERROR_IO_PENDING
            if (!Native.GetOverlappedResult(h, ov, out n, true)) return -1;
        }
        return n;
    }
    public void Dispose() { Marshal.FreeHGlobal(Buf); Marshal.FreeHGlobal(In); Native.CloseHandle(ev); Marshal.FreeHGlobal(ov); }
}

class Link
{
    static readonly Guid Iface = new Guid("6D1E0B9A-4C2F-4B8E-9A8A-5E2F1C3D7A01");
    const uint TRANSFER_IN_ZLP = 0x22C011, TRANSFER_OUT = 0x22C016, ACTIVATE = 0x22C02C, DEACTIVATE = 0x22C030,
               BUS_EVENT = 0x22C036, CLASS_INFO_EX = 0x22C03A;
    const string UrsDev = @"ACPI\QCOM0C8B\0";
    const string UrsKey = @"SYSTEM\CurrentControlSet\Enum\ACPI\QCOM0C8B\0\Device Parameters";
    const string UcmKey = @"SYSTEM\CurrentControlSet\Services\nxucm\Parameters";
    const string StateKey = @"SYSTEM\CurrentControlSet\Services\nxlink\Parameters";
    static readonly string LogPath = @"C:\peach-stage1\nxlink.log";

    volatile bool stop;
    IntPtr dev = Native.Invalid;
    uint pipeIn, pipeOut;              // IN = device->host (we write), OUT = host->device (we read)
    readonly BlockingCollection<byte[]> tx = new BlockingCollection<byte[]>(512);
    readonly Dictionary<int, TcpClient> chans = new Dictionary<int, TcpClient>();
    readonly object chLock = new object();
    long rxBytes, txBytes;
    volatile bool configured;
    int lastRxErr, stuckSince, lastKick = Environment.TickCount - 60000;
    IntPtr notify = IntPtr.Zero;
    Native.CmNotifyCb notifyCb;   // kept alive for the native side
    int sessions;

    public static void Log(string s)
    {
        try {
            var fi = new FileInfo(LogPath);
            if (fi.Exists && fi.Length > 512 * 1024) File.Delete(LogPath + ".1");
            if (fi.Exists && fi.Length > 512 * 1024) File.Move(LogPath, LogPath + ".1");
            File.AppendAllText(LogPath, DateTime.Now.ToString("MM-dd HH:mm:ss.fff ") + s + "\r\n");
        } catch { }
    }
    static void State(string name, object v)
    {
        try { using (var k = Registry.LocalMachine.CreateSubKey(StateKey)) k.SetValue(name, v); } catch { }
    }

    public void Start() { new Thread(RoleLoop) { IsBackground = true }.Start(); new Thread(UsbLoop) { IsBackground = true }.Start(); }
    public void Stop() { stop = true; CloseDev(); }

    // ---------- role ----------
    void RoleLoop()
    {
        int lastWant = -1, stable = 0;
        while (!stop) {
            try {
                int attached = 0, partner = 0;
                using (var k = Registry.LocalMachine.OpenSubKey(UcmKey))
                    if (k != null) { attached = Convert.ToInt32(k.GetValue("Attached", 0)); partner = Convert.ToInt32(k.GetValue("Partner", 0)); }
                int want = (attached == 1 && partner == 2) ? 2 : 1;   // UcmTypeCPartnerDfp = 2 -> a host is on the other end
                stable = want == lastWant ? stable + 1 : 0;
                lastWant = want;
                int cur;
                using (var k = Registry.LocalMachine.OpenSubKey(UrsKey))
                    cur = k == null ? -1 : Convert.ToInt32(k.GetValue("RoleSwitchMode", 0));
                if (cur != want && stable >= 1) {   // two consecutive reads (~2 s) agree
                    Log(string.Format("role: attached={0} partner={1} -> RoleSwitchMode {2} -> {3}", attached, partner, cur, want));
                    using (var k = Registry.LocalMachine.OpenSubKey(UrsKey, true)) k.SetValue("RoleSwitchMode", want, RegistryValueKind.DWord);
                    CloseDev();
                    var p = Process.Start(new ProcessStartInfo("pnputil.exe", "/restart-device \"" + UrsDev + "\"") { UseShellExecute = false, CreateNoWindow = true });
                    p.WaitForExit(30000);
                    State("Role", want);
                }
            } catch (Exception e) { Log("role: " + e.Message); }
            Thread.Sleep(1000);
        }
    }

    // ---------- usb ----------
    string FindIface()
    {
        var g = Iface;
        int len;
        if (Native.CM_Get_Device_Interface_List_SizeW(out len, ref g, IntPtr.Zero, 0) != 0 || len <= 1) return null;
        var buf = new char[len];
        if (Native.CM_Get_Device_Interface_ListW(ref g, IntPtr.Zero, buf, len, 0) != 0) return null;
        var s = new string(buf).Split('\0')[0];
        return s.Length > 0 ? s : null;
    }

    void CloseDev()
    {
        var h = dev;
        dev = Native.Invalid;
        configured = false;
        if (h != Native.Invalid) { Native.CancelIoEx(h, IntPtr.Zero); Native.CloseHandle(h); }
        ResetChannels();
    }

    void UsbLoop()
    {
        string lastErr = null;
        while (!stop) {
            try {
                var path = FindIface();
                if (path == null) { State("Link", "no interface"); Thread.Sleep(2000); continue; }
                var h = Native.CreateFileW(path, 0xC0000000, 3, IntPtr.Zero, 3, 0x40000000, IntPtr.Zero);   // GENERIC_RW, OVERLAPPED
                if (h == Native.Invalid) { Log("open failed " + Marshal.GetLastWin32Error()); Thread.Sleep(2000); continue; }
                dev = h;
                WatchHandle(h);
                if (!ReadPipes(h)) { Log("class info failed"); CloseDev(); Thread.Sleep(2000); continue; }
                using (var io = new Io(h, 16)) {
                    if (io.Call(ACTIVATE, 0, 0) < 0) Log("activate failed " + Marshal.GetLastWin32Error());
                }
                Log(string.Format("interface open, pipes in={0} out={1}", pipeIn, pipeOut));
                State("Link", "active");
                var rx = new Thread(() => RxLoop(h)) { IsBackground = true };
                var txt = new Thread(() => TxLoop(h)) { IsBackground = true };
                rx.Start(); txt.Start();
                EventLoop(h);   // returns when the handle dies
                CloseDev();
                UnwatchHandle();
                rx.Join(3000); txt.Join(3000);
                State("Link", "closed");
                lastErr = null;
            } catch (Exception e) {
                if (e.Message != lastErr) Log("usb: " + e);
                lastErr = e.Message;
                CloseDev();
                Thread.Sleep(2000);
            }
        }
    }

    // close our handle when PnP wants to remove/restart the device (otherwise the restart is vetoed and the device
    // ends up "pending system reboot")
    void WatchHandle(IntPtr h)
    {
        UnwatchHandle();
        var f = Marshal.AllocHGlobal(416);
        for (int i = 0; i < 416; i += 4) Marshal.WriteInt32(f, i, 0);
        Marshal.WriteInt32(f, 0, 416);   // cbSize
        Marshal.WriteInt32(f, 8, 1);     // FilterType = CM_NOTIFY_FILTER_TYPE_DEVICEHANDLE
        Marshal.WriteIntPtr(f, 16, h);   // u.DeviceHandle.hTarget
        if (notifyCb == null)
            notifyCb = (hn, ctx, action, data, size) => {
                // 2 QUERYREMOVE, 4 REMOVEPENDING, 5 REMOVECOMPLETE
                if (action == 2 || action == 4 || action == 5) { Log("pnp remove notification " + action); CloseDev(); }
                return 0;
            };
        IntPtr hn2;
        int r = Native.CM_Register_Notification(f, IntPtr.Zero, notifyCb, out hn2);
        Marshal.FreeHGlobal(f);
        if (r == 0) notify = hn2; else Log("CM_Register_Notification " + r);
    }
    void UnwatchHandle()
    {
        var n = notify;
        notify = IntPtr.Zero;
        if (n != IntPtr.Zero) ThreadPool.QueueUserWorkItem(_ => Native.CM_Unregister_Notification(n));   // never from the callback
    }

    bool ReadPipes(IntPtr h)
    {
        using (var io = new Io(h, 4096)) {
            for (int i = 0; i < 4096; i += 4) Marshal.WriteInt32(io.Buf, i, 0);
            int n = io.Call(CLASS_INFO_EX, 0, 4096);
            int err = Marshal.GetLastWin32Error();
            if (n == 0 && Marshal.ReadByte(io.Buf, 2) + Marshal.ReadByte(io.Buf, 196 + 2) + Marshal.ReadByte(io.Buf, 392 + 2) > 0) n = 4096;
            var hex = new System.Text.StringBuilder();
            for (int i = 0; i < 48; i++) hex.Append(Marshal.ReadByte(io.Buf, i).ToString("x2"));
            Log(string.Format("class info ex n={0} err={1} {2}", n, err, hex));
            if (n < 196 * 3) return false;
            pipeIn = pipeOut = uint.MaxValue;
            // USBFN_CLASS_INFORMATION_PACKET_EX: FS, HS, SS USBFN_CLASS_INTERFACE_EX (196 bytes each):
            // u8 BaseInterfaceNumber, u8 InterfaceCount, u8 PipeCount, pad, 16 x {USB_ENDPOINT_DESCRIPTOR(7)+pad, u32 PipeId}
            foreach (int sp in new[] { 2, 1, 0 }) {
                int b = sp * 196, cnt = Marshal.ReadByte(io.Buf, b + 2);
                for (int i = 0; i < cnt && i < 16; i++) {
                    int p = b + 4 + i * 12;
                    byte addr = Marshal.ReadByte(io.Buf, p + 2), attr = Marshal.ReadByte(io.Buf, p + 3);
                    uint id = (uint)Marshal.ReadInt32(io.Buf, p + 8);
                    if ((attr & 3) != 2) continue;
                    if ((addr & 0x80) != 0) pipeIn = id; else pipeOut = id;
                }
                if (pipeIn != uint.MaxValue || pipeOut != uint.MaxValue) break;
            }
            return pipeIn != uint.MaxValue && pipeOut != uint.MaxValue;
        }
    }

    void EventLoop(IntPtr h)
    {
        using (var io = new Io(h, 64)) {
            while (!stop && dev == h) {
                int n = io.Call(BUS_EVENT, 0, 64);
                if (n < 0) { Log("bus event wait ended " + Marshal.GetLastWin32Error()); return; }
                int ev = Marshal.ReadInt32(io.Buf, 0);
                string[] names = { "min", "attach", "reset", "detach", "suspend", "resume", "setup", "configured", "unconfigured", "porttype", "teardown", "setinterface" };
                Log("bus event " + (ev < names.Length ? names[ev] : ev.ToString()) + (ev == 2 ? " speed=" + Marshal.ReadInt32(io.Buf, 4) : ""));
                State("LastEvent", ev);
                if (ev == 7) configured = true;
                if (ev == 2 || ev == 3 || ev == 8 || ev == 10) { configured = false; ResetChannels(); }
                if (ev == 10) return;   // bus teardown
            }
        }
    }

    void RxLoop(IntPtr h)
    {
        var acc = new MemoryStream();
        using (var io = new Io(h, 64 * 1024)) {
            while (!stop && dev == h) {
                // 2026-12-08: no 'configured' gate - a reset right after configured never gets a second configured
                // event (seen 12-06 + 12-08: link open on the PC, no hello). A transfer simply fails until the bus is up.
                Marshal.WriteInt32(io.In, (int)pipeOut);
                int n = io.Call(TRANSFER_OUT, 4, io.Size);
                if (n < 0) {
                    int err = Marshal.GetLastWin32Error();
                    if (dev != h) return;
                    if (err != lastRxErr) { lastRxErr = err; Log("rx transfer error " + err + (configured ? "" : " (unconfigured)")); }
                    if (!configured) {
                        if (stuckSince == 0) stuckSince = Environment.TickCount;
                        if (Environment.TickCount - stuckSince > 5000 && Environment.TickCount - lastKick > 15000) {
                            lastKick = Environment.TickCount; stuckSince = 0;
                            Log("bus stuck unconfigured -> soft detach/attach");
                            using (var k = new Io(h, 16)) {
                                if (k.Call(DEACTIVATE, 0, 0) < 0) Log("deactivate failed " + Marshal.GetLastWin32Error());
                                Thread.Sleep(700);
                                if (k.Call(ACTIVATE, 0, 0) < 0) Log("activate failed " + Marshal.GetLastWin32Error());
                            }
                        }
                    } else stuckSince = 0;
                    Thread.Sleep(200);   // not configured yet / reset in progress
                    continue;
                }
                if (n == 0) continue;
                lastRxErr = 0; stuckSince = 0;
                if (!configured) { configured = true; Log("rx ok while unconfigured -> configured"); }
                Interlocked.Add(ref rxBytes, n);
                var chunk = new byte[n];
                Marshal.Copy(io.Buf, chunk, 0, n);
                acc.Write(chunk, 0, n);
                Parse(acc);
            }
        }
    }

    void Parse(MemoryStream acc)
    {
        var a = acc.GetBuffer();
        int len = (int)acc.Length, off = 0;
        while (len - off >= 4) {
            int type = a[off], ch = a[off + 1], pl = a[off + 2] | (a[off + 3] << 8);
            if (len - off < 4 + pl) break;
            Handle(type, ch, a, off + 4, pl);
            off += 4 + pl;
        }
        var rest = len - off;
        if (off > 0) { Buffer.BlockCopy(a, off, a, 0, rest); acc.SetLength(rest); }
    }

    void Handle(int type, int ch, byte[] a, int off, int pl)
    {
        switch (type) {
        case 4:   // HELLO
            ResetChannels();
            Send(4, 0, null, 0, 0);
            Log("hello from host");
            break;
        case 1: { // OPEN
            int port = pl >= 2 ? (a[off] | (a[off + 1] << 8)) : 22;
            Close(ch, false);
            try {
                var c = new TcpClient();
                c.NoDelay = true;
                c.Connect("127.0.0.1", port);
                lock (chLock) chans[ch] = c;
                sessions++;
                State("Sessions", sessions);
                var t = new Thread(() => Pump(ch, c)) { IsBackground = true };
                t.Start();
            } catch (Exception e) { Log("open " + ch + ":" + port + " failed: " + e.Message); Send(3, ch, null, 0, 0); }
            break; }
        case 2: { // DATA
            TcpClient c;
            lock (chLock) chans.TryGetValue(ch, out c);
            if (c == null) { Send(3, ch, null, 0, 0); break; }
            try { c.GetStream().Write(a, off, pl); } catch { Close(ch, true); }
            break; }
        case 3:   // CLOSE
            Close(ch, false);
            break;
        }
    }

    void Pump(int ch, TcpClient c)
    {
        var buf = new byte[16384];
        try {
            var s = c.GetStream();
            for (;;) {
                int n = s.Read(buf, 0, buf.Length);
                if (n <= 0) break;
                Send(2, ch, buf, 0, n);
            }
        } catch { }
        bool mine;
        lock (chLock) { TcpClient cur; mine = chans.TryGetValue(ch, out cur) && cur == c; if (mine) chans.Remove(ch); }
        try { c.Close(); } catch { }
        if (mine) Send(3, ch, null, 0, 0);
    }

    void Close(int ch, bool notify)
    {
        TcpClient c;
        lock (chLock) { if (chans.TryGetValue(ch, out c)) chans.Remove(ch); }
        if (c != null) try { c.Close(); } catch { }
        if (notify) Send(3, ch, null, 0, 0);
    }

    void ResetChannels()
    {
        List<TcpClient> all;
        lock (chLock) { all = new List<TcpClient>(chans.Values); chans.Clear(); }
        foreach (var c in all) try { c.Close(); } catch { }
        byte[] junk;
        while (tx.TryTake(out junk)) { }
    }

    void Send(int type, int ch, byte[] d, int off, int n)
    {
        var f = new byte[4 + n];
        f[0] = (byte)type; f[1] = (byte)ch; f[2] = (byte)n; f[3] = (byte)(n >> 8);
        if (n > 0) Buffer.BlockCopy(d, off, f, 4, n);
        if (dev == Native.Invalid) return;
        tx.TryAdd(f, 5000);
    }

    void TxLoop(IntPtr h)
    {
        using (var io = new Io(h, 64 * 1024)) {
            while (!stop && dev == h) {
                byte[] f;
                if (!tx.TryTake(out f, 500)) continue;
                int n = 0;
                do { Marshal.Copy(f, 0, io.Buf + n, f.Length); n += f.Length; }
                while (tx.Count > 0 && n + 4 + 16384 <= io.Size && tx.TryTake(out f));
                Marshal.WriteInt32(io.In, (int)pipeIn);
                if (io.Call(TRANSFER_IN_ZLP, 4, n) < 0) {
                    if (dev != h) return;
                    Log("tx failed " + Marshal.GetLastWin32Error());
                    ResetChannels();
                } else Interlocked.Add(ref txBytes, n);
            }
        }
    }
}

class Svc : ServiceBase
{
    Link link;
    public Svc() { ServiceName = "nxlink"; CanStop = true; }
    protected override void OnStart(string[] args) { Link.Log("service start"); link = new Link(); link.Start(); }
    protected override void OnStop() { Link.Log("service stop"); link.Stop(); }
    static void Main(string[] args)
    {
        if (args.Length > 0 && args[0] == "run") {
            var l = new Link(); l.Start();
            Console.WriteLine("nxlink running, log " + @"C:\peach-stage1\nxlink.log");
            Thread.Sleep(Timeout.Infinite);
        }
        ServiceBase.Run(new Svc());
    }
}
