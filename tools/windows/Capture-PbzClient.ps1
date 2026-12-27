param([Parameter(Mandatory=$true)][int]$ProcessId,[Parameter(Mandatory=$true)][string]$OutPath,[Parameter(Mandatory=$true)][string]$PbzRoot)
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class McCapWin {
  [StructLayout(LayoutKind.Sequential)] public struct RECT {public int L,T,R,B;}
  [StructLayout(LayoutKind.Sequential)] public struct POINT {public int X,Y;}
  [StructLayout(LayoutKind.Sequential)] public struct Msg {public IntPtr w; public uint m; public UIntPtr p; public IntPtr l; public uint t; public int x,y; public uint pvt;}
  [DllImport("user32.dll")] public static extern bool PeekMessageW(out Msg msg,IntPtr hwnd,uint min,uint max,uint remove);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr hwnd,out uint pid);
  [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
  [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint from,uint to,bool attach);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hwnd);
  [DllImport("user32.dll")] public static extern bool BringWindowToTop(IntPtr hwnd);
  [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr hwnd);
  [DllImport("user32.dll")] public static extern bool ShowWindowAsync(IntPtr hwnd,int cmd);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr hwnd,out RECT rect);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr hwnd,ref POINT p);
  [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr value);
}
'@
$p=Get-Process -Id $ProcessId
$p.Refresh()
if($p.Path -ine (Join-Path (Get-Item -LiteralPath $PbzRoot).FullName 'PBZ.exe')){throw 'Unexpected process: only the verified PBZ client is allowed'}
$w=$p.MainWindowHandle
if(!$w.ToInt64()){throw ('No window for PID '+$ProcessId)}
if([McCapWin]::IsIconic($w)){$null=[McCapWin]::ShowWindowAsync($w,9);Start-Sleep -Milliseconds 280}
if([McCapWin]::GetForegroundWindow() -ne $w){
    $null=[McCapWin]::SetForegroundWindow($w);Start-Sleep -Milliseconds 280
}
if([McCapWin]::GetForegroundWindow() -ne $w){
    $msg=New-Object McCapWin+Msg;$null=[McCapWin]::PeekMessageW([ref]$msg,[IntPtr]::Zero,0,0,0)
    [uint32]$other=0;$tid=[McCapWin]::GetWindowThreadProcessId([McCapWin]::GetForegroundWindow(),[ref]$other)
    $cur=[McCapWin]::GetCurrentThreadId();$attached=$false
    if($tid -and $tid -ne $cur){$attached=[McCapWin]::AttachThreadInput($cur,$tid,$true)}
    try{$null=[McCapWin]::BringWindowToTop($w);$null=[McCapWin]::SetForegroundWindow($w);Start-Sleep -Milliseconds 240}
    finally{if($attached){$null=[McCapWin]::AttachThreadInput($cur,$tid,$false)}}
}
Start-Sleep -Milliseconds 350
if([McCapWin]::GetForegroundWindow() -ne $w){throw 'PBZ is not foreground; no capture'}
$prev=[McCapWin]::SetThreadDpiAwarenessContext([IntPtr]::new(-4))
try{
    $r=New-Object McCapWin+RECT;$o=New-Object McCapWin+POINT
    if(![McCapWin]::GetClientRect($w,[ref]$r) -or ![McCapWin]::ClientToScreen($w,[ref]$o)){throw 'Cannot read window rect'}
    if($r.R -lt 320 -or $r.B -lt 180){throw 'Window client area too small'}
    if(Test-Path -LiteralPath $OutPath){throw 'Refusing to overwrite an existing capture'}
    $dir=[IO.Path]::GetDirectoryName($OutPath)
    if($dir){[IO.Directory]::CreateDirectory($dir)|Out-Null}
    $img=[Drawing.Bitmap]::new($r.R,$r.B)
    try{
        $g=[Drawing.Graphics]::FromImage($img)
        try{$g.CopyFromScreen($o.X,$o.Y,0,0,[Drawing.Size]::new($r.R,$r.B))}finally{$g.Dispose()}
        if([McCapWin]::GetForegroundWindow() -ne $w){throw 'PBZ lost foreground; discarding capture'}
        $img.Save($OutPath,[Drawing.Imaging.ImageFormat]::Png)
    }finally{$img.Dispose()}
    'CAPTURED '+$r.R+'x'+$r.B+' foreground=True'
}finally{if($prev.ToInt64()){$null=[McCapWin]::SetThreadDpiAwarenessContext($prev)}}
