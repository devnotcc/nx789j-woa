// nxlinkpc: PC side of the NX789J USB link. Talks WinUSB to the phone's GenericUsbFn interface (VID 1209 PID 8751,
// DeviceInterfaceGUID {8E2A61F3-...} from the MS OS descriptors, so WinUSB binds without a driver install) and
// forwards local TCP ports to TCP ports on the phone's 127.0.0.1.
// Usage: nxlinkpc.exe [local:remote ...]   default 2222:22   (ssh -p 2222 user@127.0.0.1)
// Frame = type u8, chan u8, len u16 LE, payload. HELLO 4, OPEN 1 (payload = remote port u16), DATA 2, CLOSE 3.
using System;
using System.Collections.Generic;
using System.IO;
using System.Net;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Threading;

static class W
{
    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode)]
    public static extern int CM_Get_Device_Interface_List_SizeW(out int len, ref Guid g, IntPtr dev, int flags);
    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode)]
    public static extern int CM_Get_Device_Interface_ListW(ref Guid g, IntPtr dev, char[] buf, int len, int flags);
    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    public static extern IntPtr CreateFileW(string n, uint a, uint s, IntPtr sa, uint d, uint f, IntPtr t);
    [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
    [DllImport("winusb.dll", SetLastError = true)] public static extern bool WinUsb_Initialize(IntPtr dev, out IntPtr h);
    [DllImport("winusb.dll")] public static extern bool WinUsb_Free(IntPtr h);
    [DllImport("winusb.dll", SetLastError = true)]
    public static extern bool WinUsb_QueryPipe(IntPtr h, byte alt, byte idx, out PipeInfo info);
    [DllImport("winusb.dll", SetLastError = true)]
    public static extern bool WinUsb_SetPipePolicy(IntPtr h, byte pipe, uint policy, uint len, ref byte val);
    [DllImport("winusb.dll", SetLastError = true)]
    public static extern bool WinUsb_ReadPipe(IntPtr h, byte pipe, byte[] buf, int len, out int got, IntPtr ov);
    [DllImport("winusb.dll", SetLastError = true)]
    public static extern bool WinUsb_WritePipe(IntPtr h, byte pipe, byte[] buf, int len, out int done, IntPtr ov);
    [DllImport("winusb.dll", SetLastError = true)] public static extern bool WinUsb_AbortPipe(IntPtr h, byte pipe);
    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    public struct Setup { public byte Rt, Req; public ushort Val, Idx, Len; }
    [DllImport("winusb.dll", SetLastError = true)]
    public static extern bool WinUsb_ControlTransfer(IntPtr h, Setup s, byte[] b, int l, out int got, IntPtr ov);
    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode)]
    public static extern int CM_Locate_DevNodeW(out int dn, string id, int flags);
    [DllImport("cfgmgr32.dll")] public static extern int CM_Get_Parent(out int parent, int dn, int flags);
    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode)]
    public static extern int CM_Get_Device_IDW(int dn, char[] buf, int len, int flags);
    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode)]
    public static extern int CM_Get_DevNode_Registry_PropertyW(int dn, int prop, out int type, char[] buf, ref int len, int flags);
    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode, EntryPoint = "CM_Get_Device_Interface_List_SizeW")]
    public static extern int CM_IfaceSizeFor(out int len, ref Guid g, string dev, int flags);
    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode, EntryPoint = "CM_Get_Device_Interface_ListW")]
    public static extern int CM_IfaceListFor(ref Guid g, string dev, char[] buf, int len, int flags);
    [DllImport("kernel32.dll", SetLastError = true)]
    public static extern bool DeviceIoControl(IntPtr h, uint code, byte[] i, int il, byte[] o, int ol, out int got, IntPtr ov);
    [StructLayout(LayoutKind.Sequential)]
    public struct PipeInfo { public int PipeType; public byte PipeId; public ushort MaximumPacketSize; public byte Interval; }
}

class Link
{
    static readonly Guid Iface = new Guid("8E2A61F3-4D1B-4C77-9F0E-2B6A9C5D7E11");
    IntPtr file = new IntPtr(-1), usb = IntPtr.Zero;
    byte pin, pout;
    volatile bool up;
    string ifacePath;
    readonly object wlock = new object(), clock = new object();
    readonly Dictionary<int, TcpClient> chans = new Dictionary<int, TcpClient>();
    int nextChan = 1;

    static readonly string LogPath = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "nxlinkpc.log");
    static void Log(string s)
    {
        var line = DateTime.Now.ToString("MM-dd HH:mm:ss ") + s;
        try { Console.WriteLine(line); } catch { }
        try { var fi = new FileInfo(LogPath); if (fi.Exists && fi.Length > 256 * 1024) fi.Delete(); File.AppendAllText(LogPath, line + Environment.NewLine); } catch { }
    }

    string Find()
    {
        var g = Iface; int len;
        if (W.CM_Get_Device_Interface_List_SizeW(out len, ref g, IntPtr.Zero, 0) != 0 || len <= 1) return null;
        var b = new char[len];
        if (W.CM_Get_Device_Interface_ListW(ref g, IntPtr.Zero, b, len, 0) != 0) return null;
        var s = new string(b).Split('\0')[0];
        return s.Length > 0 ? s : null;
    }

    bool Open()
    {
        var p = Find();
        if (p == null) return false;
        ifacePath = p;
        file = W.CreateFileW(p, 0xC0000000, 3, IntPtr.Zero, 3, 0x40000080, IntPtr.Zero);
        if (file == new IntPtr(-1)) return false;
        if (!W.WinUsb_Initialize(file, out usb)) { W.CloseHandle(file); file = new IntPtr(-1); return false; }
        pin = pout = 0;
        for (byte i = 0; i < 4; i++) {
            W.PipeInfo pi;
            if (!W.WinUsb_QueryPipe(usb, 0, i, out pi)) break;
            if (pi.PipeType != 2) continue;
            if ((pi.PipeId & 0x80) != 0) pin = pi.PipeId; else pout = pi.PipeId;
        }
        byte one = 1;
        W.WinUsb_SetPipePolicy(usb, pout, 1 /*SHORT_PACKET_TERMINATE*/, 1, ref one);
        return pin != 0 && pout != 0;
    }

    void Close()
    {
        up = false;
        if (usb != IntPtr.Zero) { W.WinUsb_AbortPipe(usb, pin); W.WinUsb_AbortPipe(usb, pout); W.WinUsb_Free(usb); usb = IntPtr.Zero; }
        if (file != new IntPtr(-1)) { W.CloseHandle(file); file = new IntPtr(-1); }
        List<TcpClient> all;
        lock (clock) { all = new List<TcpClient>(chans.Values); chans.Clear(); }
        foreach (var c in all) try { c.Close(); } catch { }
    }

    bool Send(int type, int ch, byte[] d, int off, int n)
    {
        var f = new byte[4 + n];
        f[0] = (byte)type; f[1] = (byte)ch; f[2] = (byte)n; f[3] = (byte)(n >> 8);
        if (n > 0) Buffer.BlockCopy(d, off, f, 4, n);
        lock (wlock) {
            if (usb == IntPtr.Zero) return false;
            int done;
            return W.WinUsb_WritePipe(usb, pout, f, f.Length, out done, IntPtr.Zero);
        }
    }

    public void UsbLoop()
    {
        bool said = false;
        for (;;) {
            if (!Open()) { if (!said) Log("waiting for the phone (1209:8751)..."); said = true; Close(); Thread.Sleep(1000); continue; }
            said = false;
            Log("phone link open");
            up = true;
            if (!Send(4, 0, null, 0, 0)) { Close(); Thread.Sleep(1000); continue; }
            var buf = new byte[65536];
            var acc = new MemoryStream();
            for (;;) {
                int got;
                if (!W.WinUsb_ReadPipe(usb, pin, buf, buf.Length, out got, IntPtr.Zero)) break;
                acc.Write(buf, 0, got);
                Parse(acc);
            }
            Log("phone link lost (" + Marshal.GetLastWin32Error() + ")");
            Close();
            Thread.Sleep(1000);
        }
    }

    // 2026-12-09: the phone's USB controller sometimes reports a bus reset the PC never sent (seen 6 min into a good
    // link). The phone drops to 'unconfigured' while the PC still thinks it is configured, so nothing re-enumerates,
    // and the phone's soft detach (DEACTIVATE/ACTIVATE) has no effect on the bus. Detect it here with GET_CONFIGURATION
    // (it stalls while the phone is unconfigured) and cycle the hub port = clean unplug/replug. The cycle needs admin.
    public void Watchdog()
    {
        int bad = 0, lastCycle = Environment.TickCount - 60000;
        bool lastOk = true, asleep = false; int lastErr = 0;
        Log("watchdog start");
        for (;;) {
            Thread.Sleep(3000);
            if (!up) { bad = 0; asleep = false; continue; }
            var c = new byte[1]; int got; bool ok;
            // not under wlock: a bulk write to an unconfigured phone blocks forever while holding it
            var u = usb;
            if (u == IntPtr.Zero) continue;
            ok = W.WinUsb_ControlTransfer(u, new W.Setup { Rt = 0x80, Req = 8, Len = 1 }, c, 1, out got, IntPtr.Zero)
                 && got == 1 && c[0] != 0;
            int perr = ok ? 0 : Marshal.GetLastWin32Error();
            if (ok != lastOk || perr != lastErr) { lastOk = ok; lastErr = perr; Log("config probe " + (ok ? "ok" : "failed " + perr)); }
            if (ok) { bad = 0; asleep = false; continue; }
            // only a STALL (31) means "phone unconfigured"; a timeout (121) is a suspended phone (Modern Standby) -
            // cycling its port then knocks it off the bus (and froze the phone twice). After a timeout the probe can
            // turn into a STALL while the phone is still asleep, so never cycle until a probe has succeeded again.
            if (perr == 121) asleep = true;
            if (perr != 31 || asleep) { bad = 0; continue; }
            if (++bad < 2 || Environment.TickCount - lastCycle < 30000) continue;
            lastCycle = Environment.TickCount; bad = 0;
            Log("phone lost its USB configuration -> cycling port: " + CyclePort());
        }
    }

    string CyclePort()
    {
        try {
            // \\?\USB#VID_1209&PID_8751&MI_00#6&xxx&0&0000#{guid}  ->  USB\VID_1209&PID_8751&MI_00\6&xxx&0&0000
            var parts = ifacePath.Substring(4).Split('#');
            string id = parts[0] + @"\" + parts[1] + @"\" + parts[2];
            int dn, comp, hub, t, len = 512; var b = new char[256];
            if (W.CM_Locate_DevNodeW(out dn, id, 0) != 0) return "locate failed";
            if (W.CM_Get_Parent(out comp, dn, 0) != 0 || W.CM_Get_Parent(out hub, comp, 0) != 0) return "parent failed";
            if (W.CM_Get_DevNode_Registry_PropertyW(comp, 0x0E /*CM_DRP_LOCATION_INFORMATION*/, out t, b, ref len, 0) != 0)
                return "location failed";
            var loc = new string(b).Split('\0')[0];   // Port_#0003.Hub_#0002
            int port = int.Parse(loc.Substring(6, 4));
            var hb = new char[256];
            if (W.CM_Get_Device_IDW(hub, hb, 256, 0) != 0) return "hub id failed";
            string hubId = new string(hb).Split('\0')[0];
            var g = new Guid("f18a0e88-c30c-11d0-8815-00a0c906bed8"); int il;   // GUID_DEVINTERFACE_USB_HUB
            W.CM_IfaceSizeFor(out il, ref g, hubId, 0);
            var ib = new char[Math.Max(il, 2)];
            if (W.CM_IfaceListFor(ref g, hubId, ib, ib.Length, 0) != 0) return "hub iface failed";
            var h = W.CreateFileW(new string(ib).Split('\0')[0], 0x40000000, 2, IntPtr.Zero, 3, 0, IntPtr.Zero);
            if (h == new IntPtr(-1)) return "hub open failed " + Marshal.GetLastWin32Error();
            var prm = new byte[8]; BitConverter.GetBytes(port).CopyTo(prm, 0); int got;
            bool ok = W.DeviceIoControl(h, 0x220444 /*IOCTL_USB_HUB_CYCLE_PORT*/, prm, 8, prm, 8, out got, IntPtr.Zero);
            int err = Marshal.GetLastWin32Error();
            W.CloseHandle(h);
            return ok ? "ok (port " + port + ")" : "failed " + err + (err == 31 ? " - nxlinkpc must run elevated" : "");
        } catch (Exception e) { return "error " + e.Message; }
    }

    void Parse(MemoryStream acc)
    {
        var a = acc.GetBuffer(); int len = (int)acc.Length, off = 0;
        while (len - off >= 4) {
            int type = a[off], ch = a[off + 1], pl = a[off + 2] | (a[off + 3] << 8);
            if (len - off < 4 + pl) break;
            TcpClient c;
            lock (clock) chans.TryGetValue(ch, out c);
            if (type == 2 && c != null) { try { c.GetStream().Write(a, off + 4, pl); } catch { Drop(ch, true); } }
            else if (type == 3) Drop(ch, false);
            else if (type == 4) Log("phone says hello");
            off += 4 + pl;
        }
        int rest = len - off;
        if (off > 0) { Buffer.BlockCopy(a, off, a, 0, rest); acc.SetLength(rest); }
    }

    void Drop(int ch, bool notify)
    {
        TcpClient c;
        lock (clock) { if (chans.TryGetValue(ch, out c)) chans.Remove(ch); }
        if (c != null) try { c.Close(); } catch { }
        if (notify) Send(3, ch, null, 0, 0);
    }

    public void Listen(int local, int remote)
    {
        var l = new TcpListener(IPAddress.Loopback, local);
        l.Start();
        Log(string.Format("127.0.0.1:{0} -> phone 127.0.0.1:{1}", local, remote));
        for (;;) {
            var c = l.AcceptTcpClient();
            c.NoDelay = true;
            if (!up) { c.Close(); continue; }
            int ch;
            lock (clock) {
                ch = 0;
                for (int i = 0; i < 255 && ch == 0; i++) { int k = nextChan; nextChan = nextChan % 255 + 1; if (!chans.ContainsKey(k)) ch = k; }
                if (ch != 0) chans[ch] = c;
            }
            if (ch == 0) { c.Close(); continue; }
            Send(1, ch, new byte[] { (byte)remote, (byte)(remote >> 8) }, 0, 2);
            int chan = ch;
            new Thread(() => {
                var b = new byte[16384];
                try { var s = c.GetStream(); int n; while ((n = s.Read(b, 0, b.Length)) > 0) if (!Send(2, chan, b, 0, n)) break; } catch { }
                bool mine;
                lock (clock) { TcpClient cur; mine = chans.TryGetValue(chan, out cur) && cur == c; if (mine) chans.Remove(chan); }
                try { c.Close(); } catch { }
                if (mine) Send(3, chan, null, 0, 0);
            }) { IsBackground = true }.Start();
        }
    }

    static void Main(string[] args)
    {
        bool created;
        var single = new Mutex(true, "Local\\nxlinkpc", out created);
        if (!created) return;   // already running
        var link = new Link();
        var maps = args.Length > 0 ? args : new[] { "2222:22" };
        foreach (var m in maps) {
            var p = m.Split(':'); int lo = int.Parse(p[0]), re = int.Parse(p[1]);
            new Thread(() => link.Listen(lo, re)) { IsBackground = true }.Start();
        }
        new Thread(link.Watchdog) { IsBackground = true }.Start();
        link.UsbLoop();
    }
}
