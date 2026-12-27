using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Threading;

// Local diagnostic receiver: three dedicated shared resources, one fence, no game device.
public sealed class SteveSharedReadback : IDisposable {
    readonly int width,height;
    readonly string sharedPrefix;
    readonly uint[] formats={28,10,41};
    readonly IntPtr[] textures=new IntPtr[3], handles=new IntPtr[4];
    IntPtr device,fence;
    bool offered;
    [StructLayout(LayoutKind.Sequential)] struct QueueD { public int Type, Priority, Flags, Node; }
    [StructLayout(LayoutKind.Sequential)] struct Heap { public uint Type, CPU, Pool, Node, Visible; }
    [StructLayout(LayoutKind.Sequential)] struct ResourceD {
        public uint Dim; public ulong Alignment, Width; public uint Height; public ushort Depth, Mips;
        public uint Format, Samples, Quality, Layout, Flags;
    }
    [StructLayout(LayoutKind.Explicit,Size=48)] struct CopyLocation {
        [FieldOffset(0)] public IntPtr Resource;
        [FieldOffset(8)] public uint Type;
        [FieldOffset(16)] public ulong Offset;
        [FieldOffset(24)] public uint Format;
        [FieldOffset(28)] public uint Width;
        [FieldOffset(32)] public uint Height;
        [FieldOffset(36)] public uint Depth;
        [FieldOffset(40)] public uint RowPitch;
    }
    [StructLayout(LayoutKind.Explicit,Size=32)] struct Barrier {
        [FieldOffset(8)] public IntPtr Resource;
        [FieldOffset(16)] public uint Subresource;
        [FieldOffset(20)] public uint Before;
        [FieldOffset(24)] public uint After;
    }
    [StructLayout(LayoutKind.Sequential)] struct Range { public UIntPtr Begin, End; }
    [DllImport("d3d12.dll",ExactSpelling=true)] static extern int D3D12CreateDevice(IntPtr adapter,int minimum,ref Guid id,out IntPtr dev);
    [DllImport("kernel32.dll")] static extern IntPtr GetCurrentProcess();
    [DllImport("kernel32.dll",SetLastError=true)] static extern IntPtr OpenProcess(uint requested,bool inherit,uint pid);
    [DllImport("kernel32.dll",SetLastError=true)] static extern bool DuplicateHandle(IntPtr src,IntPtr h,IntPtr dst,out IntPtr dup,uint access,bool inherit,uint flags);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr h);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int AllocQueue(IntPtr obj,ref QueueD desc,ref Guid id,out IntPtr value);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int AllocAllocator(IntPtr obj,uint type,ref Guid id,out IntPtr value);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int AllocList(IntPtr obj,uint node,uint type,IntPtr allocator,IntPtr state,ref Guid id,out IntPtr value);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int AllocResource(IntPtr obj,ref Heap h,uint flags,ref ResourceD d,uint initial,IntPtr clear,ref Guid id,out IntPtr value);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int ExportHandle(IntPtr obj,IntPtr child,IntPtr security,uint access,IntPtr name,out IntPtr handle);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int AllocFence(IntPtr obj,ulong initial,uint flags,ref Guid id,out IntPtr value);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int CloseList(IntPtr list);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate void Copy(IntPtr obj,ref CopyLocation dst,uint x,uint y,uint z,ref CopyLocation src,IntPtr box);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate void Barriers(IntPtr obj,uint n,ref Barrier item);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate void Execute(IntPtr queue,uint count,ref IntPtr list);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int Signal(IntPtr queue,IntPtr fence,ulong value);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate ulong Completed(IntPtr fence);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int Map(IntPtr resource,uint sub,ref Range query,out IntPtr data);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate void Unmap(IntPtr resource,uint sub,ref Range written);
    static T Fn<T>(IntPtr obj,int slot) where T:class {
        return (T)(object)Marshal.GetDelegateForFunctionPointer(Marshal.ReadIntPtr(Marshal.ReadIntPtr(obj),slot*IntPtr.Size),typeof(T));
    }
    static void OK(int hr,string msg){if(hr<0)throw new InvalidOperationException(msg+": HRESULT 0x"+hr.ToString("X8"));}
    readonly List<IntPtr> objects=new List<IntPtr>();
    IntPtr NewResource(uint heapType, uint heapFlags, ResourceD desc, uint state) {
        var heap=new Heap{Type=heapType,Node=1,Visible=1}; IntPtr value;
        var iid=new Guid("696442be-a72e-4059-bc79-5b5c98040fad");
        OK(Fn<AllocResource>(device,27)(device,ref heap,heapFlags,ref desc,state,IntPtr.Zero,ref iid,out value),"CreateCommittedResource");
        objects.Add(value);return value;
    }
    IntPtr NewFence(uint flags){IntPtr v;var id=new Guid("0a753dcf-c4d8-4b91-adf6-be5a60d95a76");OK(Fn<AllocFence>(device,36)(device,0,flags,ref id,out v),"CreateFence");objects.Add(v);return v;}
    IntPtr Shared(IntPtr v,string suffix) {
        IntPtr p=String.IsNullOrEmpty(sharedPrefix)?IntPtr.Zero:Marshal.StringToHGlobalUni(sharedPrefix+suffix);
        try {IntPtr result;OK(Fn<ExportHandle>(device,31)(device,v,IntPtr.Zero,0x10000000,p,out result),"CreateSharedHandle");return result;}
        finally {if(p!=IntPtr.Zero) Marshal.FreeHGlobal(p);}
    }
    public SteveSharedReadback(int width,int height):this(width,height,"") {}
    public SteveSharedReadback(int width,int height,string token) {
        if(token==null || (token.Length>0 && !System.Text.RegularExpressions.Regex.IsMatch(token,"^[a-f0-9]{32}$"))) throw new ArgumentException("invalid local sharing token");
        sharedPrefix=token.Length==0 ? "" : @"Local\MCStageSteve-"+token+"-";
        if(width<1 || width>3840 || height<1 || height>2160) throw new ArgumentOutOfRangeException("dimensions");
        this.width=width; this.height=height;
        try {
            var id=new Guid("189819f1-1db6-4b57-be54-1821339b85f7");
            OK(D3D12CreateDevice(IntPtr.Zero,0xb000,ref id,out device),"D3D12CreateDevice");objects.Add(device);
            for(int i=0;i<3;i++) {
                textures[i]=NewResource(1,1,new ResourceD{Dim=3,Width=(ulong)width,Height=(uint)height,Depth=1,Mips=1,Format=formats[i],Samples=1,Flags=0x21},0);
                handles[i]=Shared(textures[i],i.ToString());
            }
            fence=NewFence(1);handles[3]=Shared(fence,"F");
        } catch {Dispose();throw;}
    }
    public string OfferFor(int pid,string token) {
        if(offered || pid<=0 || !System.Text.RegularExpressions.Regex.IsMatch(token,"^[a-f0-9]{32}$")) throw new ArgumentException("one-shot offer");
        offered=true;
        var dst=OpenProcess(0x40,false,(uint)pid);
        if(dst==IntPtr.Zero) throw new InvalidOperationException("OpenProcess(DUP_HANDLE) "+Marshal.GetLastWin32Error());
        try {
            string data="MCSS1 "+token+" "+pid+" "+width+" "+height;
            foreach(var h in handles) {
                IntPtr dup;
                if(!DuplicateHandle(GetCurrentProcess(),h,dst,out dup,0,false,2)) throw new InvalidOperationException("DuplicateHandle "+Marshal.GetLastWin32Error());
                data+=" "+dup.ToInt64();
            }
            return data;
        } finally {CloseHandle(dst);}
    }
    static void Wait(IntPtr f,ulong value){
        var get=Fn<Completed>(f,8); var t=Stopwatch.StartNew();
        do{var v=get(f);if(v==UInt64.MaxValue)throw new InvalidOperationException("D3D12 device removed");if(v>=value)return;Thread.Sleep(5);}while(t.ElapsedMilliseconds<6000);
        throw new TimeoutException("Fence value "+value+" not reached");
    }
    public string Verify(byte[] packet, long session, long view, long surface) {
        // Read the exact MSC1 rendered record; do not trust a log line as fence evidence.
        if(!offered || packet==null || packet.Length!=56 || BitConverter.ToUInt32(packet,0)!=0x3143534d ||
           BitConverter.ToUInt16(packet,4)!=1 || BitConverter.ToUInt16(packet,6)!=2 || session<=0 || view<=0 || surface<=0 ||
           BitConverter.ToInt64(packet,8)!=session || BitConverter.ToInt64(packet,16)!=view || BitConverter.ToInt64(packet,24)!=surface ||
           BitConverter.ToInt32(packet,32)!=width || BitConverter.ToInt32(packet,36)!=height || BitConverter.ToInt64(packet,40)!=1 || BitConverter.ToInt64(packet,48)!=1)
            throw new InvalidOperationException("actual camera ID, dimensions, slot or MSC1 ACK differ");
        Wait(fence,1);
        if(Fn<Completed>(fence,8)(fence)!=1) throw new InvalidOperationException("unexpected slot generation");
        IntPtr queue,a,list;var desc=new QueueD();var id=new Guid("0ec870a6-5d7e-4c22-8cfc-5baae07616ed");
        OK(Fn<AllocQueue>(device,8)(device,ref desc,ref id,out queue),"CreateCommandQueue");objects.Add(queue);
        id=new Guid("6102dee4-af59-4b09-b999-b44d73f09b24");
        OK(Fn<AllocAllocator>(device,9)(device,0,ref id,out a),"CreateCommandAllocator");objects.Add(a);
        id=new Guid("5b160d0f-ac1b-4185-8ba8-b3ae42a5a455");
        OK(Fn<AllocList>(device,12)(device,0,0,a,IntPtr.Zero,ref id,out list),"CreateCommandList");objects.Add(list);
        var buf=new IntPtr[3];var pitch=new int[3];
        for(int i=0;i<3;i++) {
            pitch[i]=(width*(i==1?8:4)+255)&~255;
            buf[i]=NewResource(3,0,new ResourceD{Dim=1,Width=(ulong)(pitch[i]*height),Height=1,Depth=1,Mips=1,Samples=1,Layout=1},1024);
            var barrier=new Barrier{Resource=textures[i],Subresource=UInt32.MaxValue,Before=0,After=2048};Fn<Barriers>(list,26)(list,1,ref barrier);
            var src=new CopyLocation{Resource=textures[i],Type=0};
            var dst=new CopyLocation{Resource=buf[i],Type=1,Format=formats[i],Width=(uint)width,Height=(uint)height,Depth=1,RowPitch=(uint)pitch[i]};
            Fn<Copy>(list,16)(list,ref dst,0,0,0,ref src,IntPtr.Zero);
            barrier.Before=2048;barrier.After=0;Fn<Barriers>(list,26)(list,1,ref barrier);
        }
        var done=NewFence(0);OK(Fn<CloseList>(list,9)(list),"Close command list");
        Fn<Execute>(queue,10)(queue,1,ref list);OK(Fn<Signal>(queue,14)(queue,done,1),"Signal copy fence");Wait(done,1);
        var bytes=new byte[3][];
        for(int i=0;i<3;i++) {
            int size=pitch[i]*height;IntPtr ptr;var r=new Range{End=new UIntPtr((uint)size)};
            OK(Fn<Map>(buf[i],8)(buf[i],0,ref r,out ptr),"Map each readback");bytes[i]=new byte[size];
            try {Marshal.Copy(ptr,bytes[i],0,size);} finally {r=new Range();Fn<Unmap>(buf[i],9)(buf[i],0,ref r);}
        }
        int coverage=0,bad=0,minX=width,maxX=-1,minY=height,maxY=-1,minColor=255,maxColor=0;
        float d0=1,d1=0;var lo=new double[]{1,1,1};var hi=new double[]{-1,-1,-1};
        for(int y=0;y<height;y++) for(int x=0;x<width;x++) {
            int c=y*pitch[0]+4*x,n=y*pitch[1]+8*x,d=y*pitch[2]+4*x;
            float depth=BitConverter.ToSingle(bytes[2],d);
            ushort alpha=BitConverter.ToUInt16(bytes[1],n+6);
            if(bytes[0][c+3]==0) {if(depth!=0 || alpha!=0) ++bad;continue;}
            ++coverage;
            int top=height-1-y;
            minX=Math.Min(minX,x);maxX=Math.Max(maxX,x);minY=Math.Min(minY,top);maxY=Math.Max(maxY,top);
            double n2=0;
            for(int i=0;i<3;i++) {
                double f=Half(BitConverter.ToUInt16(bytes[1],n+2*i));n2+=f*f;lo[i]=Math.Min(lo[i],f);hi[i]=Math.Max(hi[i],f);
                minColor=Math.Min(minColor,bytes[0][c+i]);maxColor=Math.Max(maxColor,bytes[0][c+i]);
            }
            if(!(depth>0 && depth<1) || alpha!=0x3c00 || !(n2>.98 && n2<1.02)) ++bad;
            d0=Math.Min(d0,depth);d1=Math.Max(d1,depth);
        }
        if(coverage<30 || coverage>(long)width*height*3/4 || bad!=0 || !(d1>d0) || maxColor-minColor<10 ||
            Math.Max(hi[0]-lo[0],Math.Max(hi[1]-lo[1],hi[2]-lo[2]))<.1)
            throw new InvalidOperationException("surface pixel validation: coverage="+coverage+" bad="+bad+" depth="+d0+".."+d1);
        return "D3D12_STEVE_MATCHED="+coverage+" size="+width+"x"+height+" bounds="+minX+","+minY+","+maxX+","+maxY+
               " depth="+d0+".."+d1+" sharedFence=1";
    }
    static double Half(ushort h) {
        int exp=(h>>10)&31,m=h&1023;if(exp==31) return Double.NaN;
        return ((h&0x8000)==0?1:-1)*(exp==0?m*Math.Pow(2,-24):(1+m/1024.0)*Math.Pow(2,exp-15));
    }
    public void Dispose() {
        foreach(var h in handles) if(h!=IntPtr.Zero) CloseHandle(h);
        Array.Clear(handles,0,handles.Length);
        for(int i=objects.Count-1;i>=0;i--) Marshal.Release(objects[i]);objects.Clear();
    }
}
