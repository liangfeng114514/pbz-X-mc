using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Runtime.InteropServices;
using System.Text.RegularExpressions;
using System.Threading;

public sealed class StageIpcTiming : IDisposable {
    [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] static extern void mouse_event(uint flags,int dx,int dy,uint data,UIntPtr extra);
    readonly object gate=new object();
    readonly FileSystemWatcher watcher;
    readonly string cameraTmp;
    readonly List<Row> rows=new List<Row>(8192);
    static readonly Regex slotName=new Regex(@"^surface-[0-9a-f]{31}([0-5])\.(ack|free|input)(\.tmp)?$",RegexOptions.CultureInvariant|RegexOptions.Compiled);
    bool closed, overflow;
    struct Row { public long Stamp; public string Channel, Event; public int Slot; }

    public StageIpcTiming(string path,int pid){
        cameraTmp="camera.v1.mcb."+pid.ToString(CultureInfo.InvariantCulture)+".tmp";
        watcher=new FileSystemWatcher(path){NotifyFilter=NotifyFilters.FileName|NotifyFilters.LastWrite,InternalBufferSize=32768};
        watcher.Created+=(s,e)=>OnFile(e);
        watcher.Changed+=(s,e)=>OnFile(e);
        watcher.Deleted+=(s,e)=>OnFile(e);
        watcher.Renamed+=(s,e)=>OnFile(e);
        watcher.Error+=(s,e)=>{ lock(gate){overflow=true;} };
        watcher.EnableRaisingEvents=true;
    }
    void OnFile(FileSystemEventArgs e){
        long ms=StagePbzCapture.UtcMs();
        string name=e.Name;
        if(String.IsNullOrEmpty(name))return;
        if(name=="camera.v1.mcb")Put(ms,"camera",e.ChangeType.ToString(),-1);
        else if(name==cameraTmp)Put(ms,"camera_tmp",e.ChangeType.ToString(),-1);
        else if(name=="steve.v1.mcb")Put(ms,"steve",e.ChangeType.ToString(),-1);
        else if(name.StartsWith("surface-",StringComparison.Ordinal)){
            Match match=slotName.Match(name);
            if(match.Success)Put(ms,match.Groups[2].Value+(match.Groups[3].Success?"_tmp":""),e.ChangeType.ToString(),match.Groups[1].Value[0]-'0');
        }
    }
    void Put(long ms,string channel,string kind,int slot){
        lock(gate){
            if(closed)return;
            if(rows.Count>=32768){overflow=true;return;}
            rows.Add(new Row{Stamp=ms,Channel=channel,Event=kind,Slot=slot});
        }
    }
    public void Mark(string phase){
        if(phase!="arm"&&phase!="still_start"&&phase!="turn_start"&&phase!="stop")throw new ArgumentException("Unknown phase");
        Put(StagePbzCapture.UtcMs(),"phase",phase,-1);
    }
    public void Run(IntPtr hwnd,int durationMs,bool turns){
        if(durationMs<500||durationMs>15000)throw new ArgumentOutOfRangeException("durationMs");
        Mark(turns?"turn_start":"still_start");
        int[] offsets={2400,4300,6500}, displacements={850,-1150,1750};
        int step=0;
        var clock=Stopwatch.StartNew();
        while(clock.ElapsedMilliseconds<durationMs){
            if(hwnd==IntPtr.Zero||GetForegroundWindow()!=hwnd)throw new InvalidOperationException("PBZ lost foreground; no input sent");
            if(turns&&step<offsets.Length&&clock.ElapsedMilliseconds>=offsets[step]){
                Put(StagePbzCapture.UtcMs(),"input_action","mouse_dx_"+displacements[step].ToString(CultureInfo.InvariantCulture),-1);
                mouse_event(1,displacements[step++],0,0,UIntPtr.Zero);
            }
            Thread.Sleep(5);
        }
    }
    public bool Finish(string file){
        Dispose();
        lock(gate){
            rows.Sort((a,b)=>a.Stamp.CompareTo(b.Stamp));
            using(var writer=new StreamWriter(new FileStream(file,FileMode.CreateNew))){
                writer.WriteLine("utc_ms,channel,event,slot");
                foreach(var row in rows)writer.WriteLine("{0},{1},{2},{3}",row.Stamp,row.Channel,row.Event,row.Slot);
                if(overflow)writer.WriteLine("{0},observer,overflow,-1",StagePbzCapture.UtcMs());
            }
            return !overflow;
        }
    }
    public void Dispose(){
        lock(gate){if(closed)return;closed=true;}
        watcher.Dispose();
    }
}
