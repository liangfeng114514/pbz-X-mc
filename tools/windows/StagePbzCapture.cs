using System;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Runtime.InteropServices;
using System.Threading;

public static class StagePbzCapture {
    [StructLayout(LayoutKind.Sequential)] struct Rect { public int L,T,R,B; }
    [StructLayout(LayoutKind.Sequential)] struct Point { public int X,Y; }
    [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] static extern bool GetClientRect(IntPtr hwnd, out Rect rect);
    [DllImport("user32.dll")] static extern bool ClientToScreen(IntPtr hwnd, ref Point p);
    [DllImport("user32.dll")] static extern int GetSystemMetrics(int index);
    [DllImport("user32.dll")] static extern IntPtr GetDC(IntPtr window);
    [DllImport("user32.dll")] static extern int ReleaseDC(IntPtr window, IntPtr dc);
    [DllImport("user32.dll")] static extern IntPtr SetThreadDpiAwarenessContext(IntPtr value);
    [DllImport("gdi32.dll")] static extern bool StretchBlt(IntPtr dest,int x,int y,int w,int h,IntPtr src,int sx,int sy,int sw,int sh,uint rop);
    [DllImport("kernel32.dll")] static extern void GetSystemTimePreciseAsFileTime(out long tick);
    [DllImport("user32.dll")] static extern void keybd_event(byte v,byte scan,uint flags,UIntPtr extra);
    [DllImport("user32.dll")] static extern void mouse_event(uint flags,int dx,int dy,uint data,UIntPtr extra);

    static void Guard(IntPtr hwnd) {
        if (hwnd == IntPtr.Zero || GetForegroundWindow() != hwnd) throw new InvalidOperationException("PBZ is not foreground; no input/capture");
    }
    public static long UtcMs(){ long t; GetSystemTimePreciseAsFileTime(out t); return (t-116444736000000000L)/10000L; }
    public static void Toggle(IntPtr hwnd, bool diagnostic) {
        Guard(hwnd);
        if (diagnostic) keybd_event(116,0,0,UIntPtr.Zero);
        try {
            if(diagnostic)Thread.Sleep(80);
            Guard(hwnd);
            keybd_event(117,0,0,UIntPtr.Zero);
            try { Thread.Sleep(120); } finally { keybd_event(117,0,2,UIntPtr.Zero); }
        } finally { if (diagnostic) keybd_event(116,0,2,UIntPtr.Zero); }
    }
    public static int Capture(IntPtr hwnd,string path,int durationMs,bool turns){
        if(durationMs<500 || durationMs>15000)throw new ArgumentOutOfRangeException("durationMs");
        Guard(hwnd);
        IntPtr old=SetThreadDpiAwarenessContext(new IntPtr(-4));
        IntPtr screen=IntPtr.Zero;
        int count=0, step=0;
        int[] actionAt={2400,4300,6500}; int[] dx={850,-1150,1750};
        try{
            int vx=GetSystemMetrics(76), vy=GetSystemMetrics(77), vw=GetSystemMetrics(78), vh=GetSystemMetrics(79);
            screen=GetDC(IntPtr.Zero);
            if(screen==IntPtr.Zero)throw new InvalidOperationException("PBZ capture DC missing");
            Directory.CreateDirectory(path);
            using(var frames=new StreamWriter(new FileStream(Path.Combine(path,"screen-frames.csv"),FileMode.CreateNew)))
            using(var bmp=new Bitmap(640,360,PixelFormat.Format24bppRgb))
            using(var g=Graphics.FromImage(bmp)){
                frames.WriteLine("frame,capture_utc_ms,phase,filename");
                var clock=Stopwatch.StartNew(); long next=0;
                while(clock.ElapsedMilliseconds<durationMs){
                    Guard(hwnd);
                    long elapsed=clock.ElapsedMilliseconds;
                    if(turns && step<actionAt.Length && elapsed>=actionAt[step]){
                        frames.WriteLine("-1,"+UtcMs()+",mouse_dx_"+dx[step]+",");
                        mouse_event(1,dx[step],0,0,UIntPtr.Zero); ++step;
                    }
                    Rect r; Point p=new Point();
                    if(!GetClientRect(hwnd,out r) || !ClientToScreen(hwnd,ref p) || r.R<640 || r.B<360 || p.X<vx || p.Y<vy || p.X+r.R>vx+vw || p.Y+r.B>vy+vh)throw new InvalidOperationException("PBZ client outside capturable bounds");
                    long stamp=UtcMs(); IntPtr dc=g.GetHdc();
                    try { if(!StretchBlt(dc,0,0,640,360,screen,p.X,p.Y,r.R,r.B,0x00CC0020))throw new InvalidOperationException("PBZ capture failed"); }
                    finally { g.ReleaseHdc(dc); }
                    Guard(hwnd);
                    string name="frame-"+count.ToString("D4")+".jpg";
                    using(var file=new FileStream(Path.Combine(path,name),FileMode.CreateNew))bmp.Save(file,ImageFormat.Jpeg);
                    frames.WriteLine(count+","+stamp+","+(turns?"turn":"still")+","+name);
                    count++; next=Math.Max(next+20,clock.ElapsedMilliseconds);
                    int wait=(int)(next-clock.ElapsedMilliseconds); if(wait>0)Thread.Sleep(wait);
                }
            }
        } finally { if(screen!=IntPtr.Zero)ReleaseDC(IntPtr.Zero,screen); if(old!=IntPtr.Zero)SetThreadDpiAwarenessContext(old); }
        return count;
    }
}
