// AOEII-WXR PC test helper - synthetic XrAPI 0.5 stream + outbound capture.
//
// Compiled in-memory by PowerShell (Add-Type -Path) for tools\pc_test\pc_test.ps1.
// No runtime dependency on the relay or a headset: it is a stand-in for the
// XrApi packet source so the mod's own receive, pointer and mode logic can be
// exercised unattended on the PC test copy.
//
// Packet format (XrApi 0.4/0.5, XRAPI_V0_4_DESC.md section 3):
//   client0 <29 floats> <19+ button T/F string> <HMD name>
// Floats: L q(4) stick(2) pos(3) | R q(4) stick(2) pos(3) | HMD q(4) pos(3) |
//         ipd fovX fovY frameId
// It also listens to 7278 (mod state/mode) and 7728 (InputAPI M/K) so tests can
// assert what the mod actually emitted.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Net;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;

public class XrSynth
{
    private UdpClient poseSock;
    private UdpClient modeSock;
    private UdpClient inputSock;
    private Thread poseThread;
    private Thread modeThread;
    private Thread inputThread;
    private volatile bool running = false;

    private readonly object stateLock = new object();
    private readonly object captureLock = new object();

    private float[] leftQ = new float[] { 0f, 0f, 0f, 1f };
    private float[] rightQ = new float[] { 0f, 0f, 0f, 1f };
    private float[] hmdQ = new float[] { 0f, 0f, 0f, 1f };
    private float[] leftP = new float[] { -0.15f, -0.35f, 0.0f };
    private float[] rightP = new float[] { 0.15f, -0.35f, 0.0f };
    private float[] hmdP = new float[] { 0f, 0f, 0f };
    private readonly char[] buttons = new char[21];
    private float[] sticks = new float[] { 0f, 0f, 0f, 0f };
    private int frameId = 1;
    private float ipd = 0.064f;
    private float fovX = 90f;
    private float fovY = 90f;

    // Table geometry used to turn a requested game pixel into a hand aim ray.
    private float eyeHeight = 1.50f;
    private float tableY = 0.75f;
    private float tableW = 1.60f;
    private float tableD = 1.20f;
    private float tableNear = 0.55f;
    private float tableX = 0f;
    private float tableZ = 0f;
    private float tableYawDeg = 0f;
    private float tableScale = 1.0f;

    private readonly List<string> modeMessages = new List<string>();
    private readonly List<string> inputMessages = new List<string>();
    private string listenerError = "";
    private int poseCount = 0;

    public XrSynth()
    {
        for (int i = 0; i < buttons.Length; ++i) buttons[i] = 'F';
    }

    public string ListenerError
    {
        get { lock (captureLock) return listenerError; }
    }

    public int PoseCount
    {
        get { return poseCount; }
    }

    public string LastButtons
    {
        get { lock (stateLock) return new string(buttons); }
    }

    public string[] GetModeMessages()
    {
        lock (captureLock) return modeMessages.ToArray();
    }

    public string[] GetInputMessages()
    {
        lock (captureLock) return inputMessages.ToArray();
    }

    public void ClearCaptures()
    {
        lock (captureLock)
        {
            modeMessages.Clear();
            inputMessages.Clear();
        }
    }

    public void SetTable(float eyeH, float tY, float tW, float tD, float tNear,
                         float tX, float tZ, float tYawDeg, float tScale)
    {
        lock (stateLock)
        {
            eyeHeight = eyeH;
            tableY = tY;
            tableW = tW;
            tableD = tD;
            tableNear = tNear;
            tableX = tX;
            tableZ = tZ;
            tableYawDeg = tYawDeg;
            tableScale = tScale;
        }
    }

    public void SetButton(int index, bool down)
    {
        if (index < 0 || index >= buttons.Length) return;
        lock (stateLock) buttons[index] = down ? 'T' : 'F';
    }

    public void SetButtons(string state)
    {
        lock (stateLock)
        {
            for (int i = 0; i < buttons.Length; ++i)
                buttons[i] = (i < state.Length && (state[i] == 'T' || state[i] == 't'))
                                 ? 'T' : 'F';
        }
    }

    public void ReleaseAllButtons()
    {
        lock (stateLock)
        {
            for (int i = 0; i < buttons.Length; ++i) buttons[i] = 'F';
        }
    }

    public void SetStick(int which, float x, float y)
    {
        lock (stateLock)
        {
            if (which == 0) { sticks[0] = x; sticks[1] = y; }
            else            { sticks[2] = x; sticks[3] = y; }
        }
    }

    // Both sticks in one packet, so "larger magnitude wins" cannot be
    // observed half-applied between two updates.
    public void SetSticks(float lx, float ly, float rx, float ry)
    {
        lock (stateLock)
        {
            sticks[0] = lx; sticks[1] = ly;
            sticks[2] = rx; sticks[3] = ry;
        }
    }

    // XrApi hand position p (head-centred, metres). The mod adds eyeHeight to
    // p.y and flips z: pointer origin = (p.x, p.y + eyeHeight, -p.z).
    public void SetHandPos(bool right, float x, float y, float z)
    {
        lock (stateLock)
        {
            float[] p = right ? rightP : leftP;
            p[0] = x; p[1] = y; p[2] = z;
        }
    }

    public void MoveHand(bool right, float dx, float dy, float dz)
    {
        lock (stateLock)
        {
            float[] p = right ? rightP : leftP;
            p[0] += dx; p[1] += dy; p[2] += dz;
        }
    }

    public void SetHmdPos(float x, float y, float z)
    {
        lock (stateLock) { hmdP[0] = x; hmdP[1] = y; hmdP[2] = z; }
    }

    public void SetHmdQuat(float x, float y, float z, float w)
    {
        lock (stateLock)
        {
            double n = Math.Sqrt((double)x * x + (double)y * y + (double)z * z + (double)w * w);
            if (n < 1e-9) { hmdQ[0] = 0; hmdQ[1] = 0; hmdQ[2] = 0; hmdQ[3] = 1; }
            else { hmdQ[0] = (float)(x / n); hmdQ[1] = (float)(y / n); hmdQ[2] = (float)(z / n); hmdQ[3] = (float)(w / n); }
        }
    }

    public void AimRightAtPixel(float px, float py, int frameW, int frameH)
    {
        AimHandAtPixel(true, px, py, frameW, frameH);
    }

    public void AimLeftAtPixel(float px, float py, int frameW, int frameH)
    {
        AimHandAtPixel(false, px, py, frameW, frameH);
    }

    // Mirrors src/render/table.h / src/input/pointer.cpp to aim a hand at the
    // table point whose game pixel would be (px, py) on a frameW x frameH frame.
    // Uses the pixel centre so int(u * frameW) comes out as the requested pixel
    // for an untransformed table.
    private void AimHandAtPixel(bool right, float px, float py, int frameW, int frameH)
    {
        if (frameW <= 0 || frameH <= 0) return;
        float u = (px + 0.5f) / (float)frameW;
        float v = (py + 0.5f) / (float)frameH;

        float halfW, halfD, cx, cz, yaw;
        float wx, wy, wz, ox, oy, oz;
        lock (stateLock)
        {
            halfW = tableW * tableScale * 0.5f;
            halfD = tableD * tableScale * 0.5f;
            cx = tableX;
            cz = tableNear + tableD * 0.5f + tableZ;
            yaw = tableYawDeg * 0.0174532925f;

            float lx = (u - 0.5f) * 2f * halfW;
            float lz = (0.5f - v) * 2f * halfD;
            float cs = (float)Math.Cos(yaw), sn = (float)Math.Sin(yaw);
            wx = cx + lx * cs + lz * sn;
            wz = cz - lx * sn + lz * cs;
            wy = tableY;

            float[] p = right ? rightP : leftP;
            ox = p[0];
            oy = p[1] + eyeHeight;
            oz = -p[2];
        }

        double dx = (double)wx - ox;
        double dy = (double)wy - oy;
        double dz = (double)wz - oz;
        double len = Math.Sqrt(dx * dx + dy * dy + dz * dz);
        if (len < 1e-6) return;
        dx /= len; dy /= len; dz /= len;

        // Pointer computes dir = RotateByQuat(q, (0,0,-1)) with z flipped.
        // So the OpenXR forward f that yields room dir (dx,dy,dz) is
        // (dx, dy, -dz).
        double fbx = dx, fby = dy, fbz = -dz;

        // Quaternion rotating a = (0,0,-1) onto f:
        // cross(a,f) = (f_y, -f_x, 0), w = 1 + dot = 1 - f_z.
        double qx = fby;
        double qy = -fbx;
        double qz = 0.0;
        double qw = 1.0 - fbz;
        double qn = Math.Sqrt(qx * qx + qy * qy + qz * qz + qw * qw);
        if (qn < 1e-9) { qx = 1; qy = 0; qz = 0; qw = 0; }
        else { qx /= qn; qy /= qn; qz /= qn; qw /= qn; }

        lock (stateLock)
        {
            float[] q = right ? rightQ : leftQ;
            q[0] = (float)qx; q[1] = (float)qy; q[2] = (float)qz; q[3] = (float)qw;
        }
    }

    public void Start()
    {
        if (running) return;
        poseSock = new UdpClient();
        try
        {
            modeSock = new UdpClient();
            modeSock.Client.Bind(new IPEndPoint(IPAddress.Loopback, 7278));
        }
        catch (Exception e)
        {
            modeSock = null;
            lock (captureLock) listenerError += "7278: " + e.Message + "; ";
        }
        try
        {
            inputSock = new UdpClient();
            inputSock.Client.Bind(new IPEndPoint(IPAddress.Loopback, 7728));
        }
        catch (Exception e)
        {
            inputSock = null;
            lock (captureLock) listenerError += "7728: " + e.Message + "; ";
        }
        if (modeSock != null) { modeSock.Client.ReceiveTimeout = 200; }
        if (inputSock != null) { inputSock.Client.ReceiveTimeout = 200; }

        running = true;
        poseThread = new Thread(PoseLoop);
        poseThread.IsBackground = true;
        poseThread.Start();
        if (modeSock != null)
        {
            modeThread = new Thread(delegate() { ListenLoop(modeSock, true); });
            modeThread.IsBackground = true;
            modeThread.Start();
        }
        if (inputSock != null)
        {
            inputThread = new Thread(delegate() { ListenLoop(inputSock, false); });
            inputThread.IsBackground = true;
            inputThread.Start();
        }
    }

    public void Stop()
    {
        running = false;
        try { if (poseSock != null) poseSock.Close(); } catch (Exception) { }
        try { if (modeSock != null) modeSock.Close(); } catch (Exception) { }
        try { if (inputSock != null) inputSock.Close(); } catch (Exception) { }
        try { if (poseThread != null) poseThread.Join(600); } catch (Exception) { }
        try { if (modeThread != null) modeThread.Join(600); } catch (Exception) { }
        try { if (inputThread != null) inputThread.Join(600); } catch (Exception) { }
    }

    private static void AppendFloat(StringBuilder sb, float v)
    {
        if (float.IsNaN(v) || float.IsInfinity(v)) v = 0f;
        sb.Append(' ').Append(v.ToString("0.######", CultureInfo.InvariantCulture));
    }

    private void PoseLoop()
    {
        IPEndPoint ep = new IPEndPoint(IPAddress.Loopback, 7872);
        byte[] data = new byte[0];
        while (running)
        {
            StringBuilder sb = new StringBuilder(320);
            lock (stateLock)
            {
                sb.Append("client0");
                for (int i = 0; i < 4; ++i) AppendFloat(sb, leftQ[i]);
                AppendFloat(sb, sticks[0]); AppendFloat(sb, sticks[1]);
                for (int i = 0; i < 3; ++i) AppendFloat(sb, leftP[i]);
                for (int i = 0; i < 4; ++i) AppendFloat(sb, rightQ[i]);
                AppendFloat(sb, sticks[2]); AppendFloat(sb, sticks[3]);
                for (int i = 0; i < 3; ++i) AppendFloat(sb, rightP[i]);
                for (int i = 0; i < 4; ++i) AppendFloat(sb, hmdQ[i]);
                for (int i = 0; i < 3; ++i) AppendFloat(sb, hmdP[i]);
                AppendFloat(sb, ipd);
                AppendFloat(sb, fovX);
                AppendFloat(sb, fovY);
                AppendFloat(sb, (float)frameId);
                sb.Append(' ');
                for (int i = 0; i < buttons.Length; ++i) sb.Append(buttons[i]);
                sb.Append(" META");
                frameId = (frameId >= 250) ? 1 : frameId + 1;
            }
            data = Encoding.ASCII.GetBytes(sb.ToString());
            try
            {
                poseSock.Send(data, data.Length, ep);
                Interlocked.Increment(ref poseCount);
            }
            catch (Exception)
            {
                if (!running) break;
            }
            Thread.Sleep(10);
        }
    }

    private void ListenLoop(UdpClient sock, bool isMode)
    {
        IPEndPoint ep = new IPEndPoint(IPAddress.Any, 0);
        while (running)
        {
            try
            {
                byte[] got = sock.Receive(ref ep);
                if (got == null || got.Length == 0) continue;
                string s = Encoding.ASCII.GetString(got).Trim();
                if (s.Length == 0) continue;
                lock (captureLock)
                {
                    if (isMode)
                    {
                        if (modeMessages.Count < 20000) modeMessages.Add(s);
                    }
                    else
                    {
                        if (inputMessages.Count < 20000) inputMessages.Add(s);
                    }
                }
            }
            catch (SocketException)
            {
                if (!running) break;
            }
            catch (ObjectDisposedException)
            {
                break;
            }
            catch (Exception)
            {
                if (!running) break;
            }
        }
    }
}

// Post a real key message to a game window, for testing the gameplay key
// filter (the mod should swallow ENTER/SPACE/X/Y/A/B during a match).
public static class PcKeys
{
    [DllImport("user32.dll", CharSet = CharSet.Ansi, EntryPoint = "FindWindowA")]
    private static extern IntPtr FindWindowA(string cls, string title);

    [DllImport("user32.dll", EntryPoint = "PostMessageA")]
    private static extern bool PostMessageA(IntPtr h, uint msg, IntPtr wp, IntPtr lp);

    public static bool PostKey(string windowClass, int vk)
    {
        IntPtr hwnd = FindWindowA(windowClass, null);
        if (hwnd == IntPtr.Zero) return false;
        PostMessageA(hwnd, 0x0100, (IntPtr)vk, IntPtr.Zero);  // WM_KEYDOWN
        Thread.Sleep(30);
        PostMessageA(hwnd, 0x0101, (IntPtr)vk, IntPtr.Zero);  // WM_KEYUP
        return true;
    }
}

// Capture/restore the primary display mode (the game can switch it even in
// windowed mode; killing it otherwise leaves the desktop at the game's mode).
public static class PcDisplay
{
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Ansi)]
    public struct DEVMODEA
    {
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string dmDeviceName;
        public short dmSpecVersion;
        public short dmDriverVersion;
        public short dmSize;
        public short dmDriverExtra;
        public int dmFields;
        public int dmPositionX;
        public int dmPositionY;
        public int dmDisplayOrientation;
        public int dmDisplayFixedOutput;
        public short dmColor;
        public short dmDuplex;
        public short dmYResolution;
        public short dmTTOption;
        public short dmCollate;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string dmFormName;
        public short dmLogPixels;
        public int dmBitsPerPel;
        public int dmPelsWidth;
        public int dmPelsHeight;
        public int dmDisplayFlags;
        public int dmDisplayFrequency;
        public int dmICMMethod;
        public int dmICMIntent;
        public int dmMediaType;
        public int dmDitherType;
        public int dmReserved1;
        public int dmReserved2;
        public int dmPanningWidth;
        public int dmPanningHeight;
    }

    [DllImport("user32.dll", CharSet = CharSet.Ansi, EntryPoint = "EnumDisplaySettingsA")]
    private static extern bool EnumDisplaySettingsA(string deviceName, int modeNum, ref DEVMODEA devMode);

    [DllImport("user32.dll", CharSet = CharSet.Ansi, EntryPoint = "ChangeDisplaySettingsA")]
    private static extern int ChangeDisplaySettingsRef(ref DEVMODEA devMode, int flags);

    [DllImport("user32.dll", EntryPoint = "ChangeDisplaySettingsA")]
    private static extern int ChangeDisplaySettingsNull(IntPtr devMode, int flags);

    private static DEVMODEA orig;
    private static bool haveOrig = false;

    public static bool Capture()
    {
        orig = new DEVMODEA();
        orig.dmSize = (short)Marshal.SizeOf(typeof(DEVMODEA));
        haveOrig = EnumDisplaySettingsA(null, -1, ref orig);
        return haveOrig;
    }

    public static void Restore()
    {
        if (!haveOrig) return;
        int r = ChangeDisplaySettingsRef(ref orig, 0);
        if (r != 0) ChangeDisplaySettingsNull(IntPtr.Zero, 0);
    }
}
