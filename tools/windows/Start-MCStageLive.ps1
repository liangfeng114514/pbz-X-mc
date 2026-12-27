[CmdletBinding(DefaultParameterSetName='Run')]
param(
    [Parameter(Mandatory,ParameterSetName='Run')]
    [string]$PbzRoot,
    [Parameter(Mandatory,ParameterSetName='Run')]
    [string]$MinecraftRoot,
    [Parameter(Mandatory,ParameterSetName='Run')]
    [string]$JavaExe,
    [Parameter(Mandatory,ParameterSetName='Run')]
    [string]$MinecraftArgFile,
    [Parameter(Mandatory,ParameterSetName='Run')]
    [ValidatePattern('^[A-Fa-f0-9]{64}$')][string]$PbzDllSha256,
    [Parameter(Mandatory,ParameterSetName='Run')]
    [ValidatePattern('^[A-Fa-f0-9]{64}$')][string]$ForgeJarSha256,
    [Parameter(ParameterSetName='Run')][switch]$CheckOnly,
    [Parameter(Mandatory,ParameterSetName='Slots')][switch]$TestSlots
)
$ErrorActionPreference='Stop'
if(-not [Environment]::Is64BitProcess){throw 'Use 64-bit Windows PowerShell.'}
[Console]::OutputEncoding=[Text.UTF8Encoding]::new($false)
$helper=Join-Path $PSScriptRoot 'SteveSharedReadbackNamed.cs'
$width=2560;$height=1440
function Require-File([string]$p){
    if(!(Test-Path -LiteralPath $p -PathType Leaf)){throw ('Missing required file: '+$p)}
}
function Require-Hash([string]$p,[string]$h){
    Require-File $p
    if((Get-FileHash -LiteralPath $p).Hash -cne $h){throw ('Refusing unexpected version: '+$p)}
}
function Read-Lines([string]$p,[string]$pattern){
    if(Test-Path -LiteralPath $p -PathType Leaf){Select-String -LiteralPath $p -Pattern $pattern}
}
function New-Text([string]$file,[string]$text){
    $f=[IO.File]::Open($file,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::None)
    try{$b=[Text.Encoding]::ASCII.GetBytes($text);$f.Write($b,0,$b.Length)}finally{$f.Dispose()}
}
function Publish-Text([string]$file,[string]$text){
    $tmp=$file+'.launch.tmp';New-Text $tmp $text
    try{[IO.File]::Move($tmp,$file)}finally{if(Test-Path -LiteralPath $tmp){Remove-Item -LiteralPath $tmp}}
}
function Remove-IfExact([string]$p,[string]$text){
    if((Test-Path -LiteralPath $p -PathType Leaf) -and [IO.File]::ReadAllText($p,[Text.Encoding]::ASCII) -ceq $text){Remove-Item -LiteralPath $p}
}
function Stage-Processes {
    Get-CimInstance Win32_Process -Filter "Name='java.exe' OR Name='javaw.exe'" | Where-Object {
        $_.CommandLine -and ($_.CommandLine.IndexOf($mc,[StringComparison]::OrdinalIgnoreCase) -ge 0 -or $_.CommandLine.IndexOf($argfile,[StringComparison]::OrdinalIgnoreCase) -ge 0)
    }
}
function New-Slots([string]$nonceRoot,[Collections.Generic.List[object]]$slots){
    foreach($i in 0..5){$slots.Add([SteveSharedReadback]::new($width,$height,($nonceRoot+$i)))}
}
function Existing-Path([string]$p,[bool]$directory){
    $i=Get-Item -LiteralPath $p
    if($i.PSIsContainer -ne $directory){throw 'Unexpected input path type'}
    $i.FullName
}
function Read-LocalArgFile([string]$p){
    # Supported format: one token per line, plain or double-quoted; use / in
    # paths (Java interprets backslashes inside quoted response-file tokens).
    foreach($line in [IO.File]::ReadAllLines($p)){
        $line=$line.Trim()
        if(!$line -or $line.StartsWith('#')){continue}
        if($line -cmatch '^"([^"\\]+)"$'){$value=$Matches[1]}
        elseif($line -cmatch '^[^\s#"''\\]+$'){$value=$line}
        else{throw 'Use one Java argument per line, double quotes for spaces, and forward slashes in paths.'}
        if($value.StartsWith('@') -or $value.StartsWith('-Dmcstage.',[StringComparison]::OrdinalIgnoreCase) -or $value -eq '--disable-@files'){
            throw 'Do not include nested response files or bridge JVM properties.'
        }
        $value
    }
}
function Require-GameArg([string[]]$argv,[string]$key,[string]$value){
    $hits=@(for($i=0;$i -lt $argv.Length;$i++){if($argv[$i] -ceq $key){$i}})
    if($hits.Count -ne 1 -or $hits[0]+1 -ge $argv.Length -or $argv[$hits[0]+1] -cne $value){
        throw ('Missing or mismatched Forge argument: '+$key)
    }
}
Require-File $helper
if(!$TestSlots){
    $mc=Existing-Path $MinecraftRoot $true
    $PbzRoot=Existing-Path $PbzRoot $true
    $mcExe=Existing-Path $JavaExe $false
    $argfile=Existing-Path $MinecraftArgFile $false
    $isolatedWorld=Join-Path $mc 'saves\MCStage_Studio\level.dat'
    $mcLog=Join-Path $mc 'logs\latest.log'
    $pbzExe=Join-Path $PbzRoot 'PBZ.exe'
    $pbzLog=Join-Path $PbzRoot 'ue4ss\UE4SS.log'
    $anchorScript=Join-Path $PbzRoot 'ue4ss\Mods\MCStageAnchor\Scripts\main.lua'
    $bridgeDll=Join-Path $PbzRoot 'ue4ss\Mods\MCStageBridge\dlls\main.dll'
    $jar=Join-Path $mc 'mods\mcstagebridge-live.jar'
    Require-File $isolatedWorld;Require-File $pbzExe
    Require-Hash $anchorScript '071E021A5D41891F093C5110799882BC23ED97A900AF29EC3D84A1B8E4DCE1E0'
    Require-Hash $bridgeDll $PbzDllSha256.ToUpperInvariant()
    Require-Hash $jar $ForgeJarSha256.ToUpperInvariant()
    $argv=@(Read-LocalArgFile $argfile)
    if($argv -cnotcontains 'cpw.mods.bootstraplauncher.BootstrapLauncher' -or
       @($argv | Where-Object {$_ -match '^--(server|port|quickPlayMultiplayer|quickPlayRealms)(=|$)'}).Count){
        throw 'Use the standard Forge client main class and only the isolated single-player world.'
    }
    Require-GameArg $argv '--gameDir' ($mc.Replace('\','/'))
    Require-GameArg $argv '--quickPlaySingleplayer' 'MCStage_Studio'
    Require-GameArg $argv '--launchTarget' 'forgeclient'
    Require-GameArg $argv '--fml.mcVersion' '1.20.1'
    Require-GameArg $argv '--fml.forgeVersion' '47.4.29'
    if($CheckOnly){'STEVE_LIVE_DEPENDENCIES_OK (no launch)';return}
}
Add-Type -Path $helper
$slots=[Collections.Generic.List[object]]::new()
$nonceRoot=[Guid]::NewGuid().ToString('N').Substring(0,31)
$token=$nonceRoot+'0'
if($TestSlots){
    try {New-Slots $nonceRoot $slots;if($slots.Count -ne 6){throw 'Six D3D12 slots required'};'STEVE_LIVE_SIX_D3D12_SLOTS_CREATED'}
    finally {foreach($s in $slots){$s.Dispose()}}
    return
}
$mutex=[Threading.Mutex]::new($false,'Local\MCStageStevePreviewDesktop')
$own=$false;$mcProc=$null;$calOwned=$false;$hostOwned=$false
$ipc=Join-Path $env:LOCALAPPDATA 'MCStageBridge'
$anchor=Join-Path $ipc 'camera-anchor.v1.txt'
$mailbox=Join-Path $ipc 'camera.v1.mcb'
$cal=$null;$hostFile=$null;$hostText='MCSP2 '+$token
$run=Join-Path (Join-Path $mc 'mcstage-run') ('run-'+$token)
try {
    try{$own=$mutex.WaitOne(0)}catch [Threading.AbandonedMutexException]{$own=$true}
    if(!$own){throw 'A Steve preview is already running'}
    $processes=@(Get-Process PBZ -ErrorAction SilentlyContinue | Where-Object {$_.Path -eq $pbzExe -and $_.MainWindowHandle.ToInt64()})
    if($processes.Count -ne 1){throw 'Start one PBZ game, enter an offline scene, stand still, and press F10 once.'}
    $pbz=$processes[0]
    if($pbz.Modules|Where-Object ModuleName -eq 'renderdoc.dll'){throw 'Close the capture-enabled PBZ process first'}
    if((Get-Item -LiteralPath $pbzLog).LastWriteTimeUtc -lt $pbz.StartTime.ToUniversalTime()){throw 'UE4SS log is not from the current PBZ process'}
    if(!@(Read-Lines $pbzLog '\[MCStageDraw\] native scene preview initialized=true').Count){throw 'PBZ stage pipeline not loaded'}
    $anchorRows=@(Read-Lines $pbzLog '\[MCStageAnchor\] PBZ_ANCHOR x=([-0-9.]+) y=([-0-9.]+) z=([-0-9.]+) fx=([-0-9.]+) fy=([-0-9.]+) half=([0-9.]+)')
    if($anchorRows.Count -ne 1){throw 'In the offline PBZ scene, stand still and press F10 once in a fresh PBZ process'}
    $h=$anchorRows[0].Matches[0].Groups
    $armCount=@(Read-Lines $pbzLog '\[MCStageCamera\] stream armed;').Count
    $endCount=@(Read-Lines $pbzLog '\[MCStageCamera\] stream ended reason=').Count
    if($armCount -ne $endCount){throw 'There is an active or unclosed F6 session. Restart PBZ normally.'}
    if(@(Stage-Processes).Count){throw 'Isolated Minecraft is already running; no file was changed'}
    [IO.Directory]::CreateDirectory($ipc)|Out-Null
    $hostFile=Join-Path $ipc ('surface-host-'+$pbz.Id+'.txt')
    foreach($f in @($anchor,$mailbox,$hostFile,$run)){
        if(Test-Path -LiteralPath $f){throw ('Existing file left untouched: '+$f)}
    }
    New-Slots $nonceRoot $slots
    [IO.Directory]::CreateDirectory($run)|Out-Null
    $previous=(Get-Item -LiteralPath $mcLog -ErrorAction SilentlyContinue).LastWriteTimeUtc
    Require-Hash $jar $ForgeJarSha256.ToUpperInvariant()
    if(-not ('MCStageWindowFit' -as [type])){
        Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class MCStageWindowFit {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L,T,R,B; }
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr value);
    [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr value);
    public static void Aware() {
        try { SetProcessDpiAwarenessContext(new IntPtr(-4)); } catch {}
        try { SetThreadDpiAwarenessContext(new IntPtr(-4)); } catch {}
    }
    public static bool Fit(IntPtr h, int w, int hgt) {
        if (h == IntPtr.Zero) return false;
        Aware();
        RECT c, wr;
        if (!GetClientRect(h, out c) || !GetWindowRect(h, out wr)) return false;
        int cw = c.R - c.L, ch = c.B - c.T;
        if (cw == w && ch == hgt) return true;
        int ww = w + ((wr.R - wr.L) - cw), wh = hgt + ((wr.B - wr.T) - ch);
        return SetWindowPos(h, IntPtr.Zero, 0, 0, ww, wh, 0x0002 | 0x0004 | 0x0010);
    }
}
'@
    }
    $mcProc=Start-Process -FilePath $mcExe -WorkingDirectory $mc -PassThru -ArgumentList @(
        '-Dmcstage.enabled=true','-Dmcstage.cameraStage=true','-Dmcstage.liveStage=true','-Dmcstage.surfaceProbe=true',('-Dmcstage.sharedToken='+$token),('@"'+$argfile+'"')
    ) -RedirectStandardOutput (Join-Path $run 'minecraft.out.txt') -RedirectStandardError (Join-Path $run 'minecraft.err.txt')
    $null=$mcProc.Handle
    $deadline=[datetime]::UtcNow.AddSeconds(115);$mcAnchor=$null
    do {
        if([datetime]::UtcNow -gt $deadline){throw 'Isolated MC did not report a 2560x1440 anchor in time.'}
        if($mcProc.HasExited){throw ('Isolated Forge exited: '+$mcProc.ExitCode)}
        if($pbz.HasExited){throw 'PBZ exited during launch'}
        $mcProc.Refresh()
        if($mcProc.MainWindowHandle -ne [IntPtr]::Zero){[void][MCStageWindowFit]::Fit($mcProc.MainWindowHandle,$width,$height)}
        $item=Get-Item -LiteralPath $mcLog -ErrorAction SilentlyContinue
        if($item -and (!$previous -or $item.LastWriteTimeUtc -gt $previous)){
            if(@(Read-Lines $mcLog 'InvalidInjectionException|InjectionError|Mixin apply failed').Count){throw 'Forge render hook failed; inspect the isolated log'}
            $cand=@(Read-Lines $mcLog '\[MCStageCamera\] MC_ANCHOR x=([-0-9.Ee+]+) y=([-0-9.Ee+]+) z=([-0-9.Ee+]+) yaw=([-0-9.Ee+]+) target=(\d+)x(\d+)')|Select-Object -Last 1
            if($cand){
                $cg=$cand.Matches[0].Groups
                if([int]$cg[5].Value -eq $width -and [int]$cg[6].Value -eq $height){$mcAnchor=$cand;break}
            }
        }
        Start-Sleep -Milliseconds 500
    }while($true)
    if(!$mcAnchor){throw 'MCStage_Studio did not produce a fresh standing anchor. Do not use a normal Minecraft save.'}
    $mcProc.Refresh();$child=Get-CimInstance Win32_Process -Filter ('ProcessId='+$mcProc.Id)
    if($mcProc.HasExited -or !$mcProc.MainWindowHandle.ToInt64() -or $mcProc.MainWindowTitle -notmatch 'Minecraft' -or $mcProc.Path -ne $mcExe -or
       !$child.CommandLine -or !$child.CommandLine.Contains('mcstage.sharedToken='+$token) -or !$child.CommandLine.Contains($argfile)){
        throw 'No verified isolated Forge process; shared handles were not transmitted'
    }
    $v=$mcAnchor.Matches[0].Groups
    if([int]$v[5].Value -ne $width -or [int]$v[6].Value -ne $height){throw 'Unexpected isolated MC viewport; expected 2560x1440'}
    $culture=[Globalization.CultureInfo]::InvariantCulture
    $yaw=[double]::Parse($v[4].Value,$culture)*[Math]::PI/180
    $sin=(-[Math]::Sin($yaw)).ToString('G17',$culture);$cos=([Math]::Cos($yaw)).ToString('G17',$culture)
    $cal=(@('MCStageAnchor1',$h[1].Value,$h[2].Value,$h[3].Value,$v[1].Value,$v[2].Value,$v[3].Value,$h[4].Value,$h[5].Value,$sin,$cos,'100') -join ' ')+"`n"
    foreach($i in 0..5){
        $nonce=$nonceRoot+$i
        Publish-Text (Join-Path $ipc ('surface-'+$nonce+'.offer')) ($slots[$i].OfferFor($mcProc.Id,$nonce))
    }
    Publish-Text $anchor $cal;$calOwned=$true
    Publish-Text $hostFile $hostText;$hostOwned=$true
    Write-Host 'Keep isolated client in third person; press F6 in PBZ window to start/stop sync; do not switch away after F6.'
    $armed=$false
    do {
        if($mcProc.HasExited -or $pbz.HasExited){throw 'One of the game clients exited'}
        $arms=@(Read-Lines $pbzLog '\[MCStageCamera\] stream armed;')
        if(!$armed -and $arms.Count -gt $armCount){$armed=$true}
        if($armed){
            $ends=@(Read-Lines $pbzLog '\[MCStageCamera\] stream ended reason=')
            if($ends.Count -gt $endCount){
                Read-Lines $pbzLog '\[MCStageLive\]|\[MCStageDraw\].*submitted=' | Where-Object {$_.LineNumber -gt $arms[-1].LineNumber} | ForEach-Object {$_.Line}
                $ends[-1].Line
                break
            }
        }
        Start-Sleep -Milliseconds 350
    }while($true)
    if(!$armed -or !$ends -or $ends.Count -le $endCount){throw 'No full bounded F6 session was observed. Inspect UE4SS.log and the isolated Minecraft logs.'}
}finally{
    if($own){
        # Withdraw this launcher-owned entry before closing the client. C++ owns the camera mailbox.
        if($hostOwned){try{Remove-IfExact $hostFile $hostText}catch{Write-Warning $_}}
        if($calOwned){try{Remove-IfExact $anchor $cal}catch{Write-Warning $_}}
        if($mcProc -and !$mcProc.HasExited){
            try{$mcProc.Refresh();if($mcProc.MainWindowHandle.ToInt64() -and $mcProc.CloseMainWindow()){$null=$mcProc.WaitForExit(25000)}}catch{Write-Warning $_}
        }
        foreach($i in 0..5){
            foreach($ext in '.offer','.ack','.ack.tmp','.free','.free.tmp','.input','.input.tmp'){
                $file=Join-Path $ipc ('surface-'+$nonceRoot+$i+$ext)
                if(Test-Path -LiteralPath $file){try{Remove-Item -LiteralPath $file}catch{Write-Warning $_}}
            }
        }
        foreach($s in $slots){try{$s.Dispose()}catch{Write-Warning $_}}
        $mutex.ReleaseMutex()
    }
    $mutex.Dispose()
}
