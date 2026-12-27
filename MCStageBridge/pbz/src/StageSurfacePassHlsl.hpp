#pragma once
// Small one-shot diagnostic rasterizer. D3D12 binds only the verified A/B/C
// plus live SceneVelocity and, when verified, the water depth plane. Velocity
// carries a jitter-free camera and root delta when consecutive 3D views exist.
namespace stage::surface {
inline constexpr char passHlsl[]=R"hlsl(
Texture2D<float4> LinearAlbedoCoverage : register(t0);
Texture2D<float4> McWorldNormal : register(t1);
Texture2D<float>  GlDepth : register(t2);
Texture2D<float>  MainDepth : register(t3);
Texture2D<float>  VisibleSteve : register(t4);
cbuffer SurfaceConstants : register(b0) {
    float4 Rect;
    float4 DepthCoeff;
    float4 PixelShift;
    float4 NormalRow0,NormalRow1,NormalRow2;
    float4 ClipRow0,ClipRow1,ClipRow2,ClipRow3;
    float4 PrevRowX,PrevRowY,PrevRowW;
    float4 VelocityInfo;
};
struct VSOut { float4 pos : SV_Position; };
VSOut VS(uint i : SV_VertexID) {
    float2 p=float2((i<<1)&2,i&2);
    VSOut o;o.pos=float4(p*float2(2,-2)+float2(-1,1),0,1);return o;
}
struct PSOut {
    float4 normal : SV_Target0;
    float4 material : SV_Target1;
    float4 albedo : SV_Target2;
    float4 velocity : SV_Target3;
    float covered : SV_Target4;
    float depth : SV_Depth;
};
float4 depthPoint(float2 p,float z) {
    return float4((p*2/Rect.zw-1)*z,z,1);
}
float4 encodeVelocity(int2 p,float depthCm){
    float2 v=0;
    if(VelocityInfo.z>0){
        const float4 d=depthPoint(float2(p)+0.5,depthCm);
        const float3 curr=float3(dot(ClipRow0,d),dot(ClipRow1,d),dot(ClipRow3,d));
        const float3 prev=float3(dot(PrevRowX,d),dot(PrevRowY,d),dot(PrevRowW,d));
        if(curr.z>1&&prev.z>1) v=clamp(curr.xy/curr.z-VelocityInfo.xy-prev.xy/prev.z,-1.9,1.9);
    }
    return float4(v*0.2495+32767.0/65535.0,0,0);
}
bool evaluate(int3 pt,float liveDepth,bool motion,out float4 albedo,out float3 normal,out float deviceDepth,out float depthCm){
    albedo=LinearAlbedoCoverage.Load(pt);
    normal=0;deviceDepth=0;depthCm=0;
    const float z=GlDepth.Load(pt);
    if(!all(isfinite(albedo))||albedo.a<0.09||!(z>0&&z<1))return false;
    const float3 mc=McWorldNormal.Load(pt).xyz;
    const float3 n=float3(dot(NormalRow0.xyz,mc),dot(NormalRow1.xyz,mc),dot(NormalRow2.xyz,mc));
    const float len2=dot(n,n);
    if(!(len2>.9&&len2<1.1))return false;
    const float denom=2*z-1+DepthCoeff.x;
    if(!(denom<0)||!(DepthCoeff.y<0))return false;
    deviceDepth=motion?liveDepth:(DepthCoeff.z+DepthCoeff.w*(denom/DepthCoeff.y));
    depthCm=DepthCoeff.y/denom;
    normal=n*rsqrt(len2);
    return deviceDepth>0&&deviceDepth<1;
}
PSOut shade(int3 pt, float liveDepth, bool motion) {
    float4 albedo;float3 n;float depth,cm;
    if(!evaluate(pt,liveDepth,motion,albedo,n,depth,cm))discard;
    PSOut o;
    o.normal=float4(n*.5+.5,0);
    o.material=float4(0,.5,.75,1./255.); // DefaultLit, no fictional skin material parameters.
    o.albedo=float4(saturate(albedo.rgb),1);
    o.velocity=encodeVelocity(pt.xy,cm);
    o.covered=1;
    o.depth=depth;
    return o;
}
bool directSample(float2 screen,out int3 pt){
    const float2 pixel=screen-Rect.xy-PixelShift.xy;
    pt=int3(int(pixel.x),int(Rect.w)-1-int(pixel.y),0);
    return all(pixel>=0)&&all(pixel<Rect.zw);
}
PSOut PS(VSOut v) {
    int3 pt;if(!directSample(v.pos.xy,pt))discard;
    return shade(pt,0,false);
}
float PSDepth(VSOut v) : SV_Depth {
    const int3 p=int3(int2(v.pos.xy),0);
    if(VisibleSteve.Load(p)<0.5)discard;
    // This pixel survived the real opaque draw; copy that exact, already
    // rasterized depth, rather than independently reprojecting it again.
    return MainDepth.Load(p);
}
// Eight source samples share a geometry invocation. Emit the same per-sample
// alpha-tested quads only for covered pixels; the GL packing is unchanged.
struct SourcePoint { float4 pos : SV_Position; nointerpolation uint2 source : TEXCOORD0; };
SourcePoint VSProject(uint id : SV_VertexID){
    const uint row=(uint(Rect.z)+3)/4;
    SourcePoint o;
    o.pos=float4(0,0,0,1);o.source=uint2((id%row)*4,(id/row)*2);
    return o;
}
float viewDepth(float raw){
    float den=2*raw-1+DepthCoeff.x;
    return raw>0&&raw<1&&den<0 ? DepthCoeff.y/den : 0;
}
bool neighborDepth(int2 p,float center,out float raw){
    raw=0;
    if(any(p<0)||any(float2(p)>=Rect.zw)||LinearAlbedoCoverage.Load(int3(p,0)).a<0.09)return false;
    raw=GlDepth.Load(int3(p,0));const float cm=viewDepth(raw);
    return cm>0&&abs(cm-center)<=max(0.8,center*.03);
}
float slope(int2 p,int2 axis,float raw,float cm){
    float l,r;
    bool left=neighborDepth(p-axis,cm,l),right=neighborDepth(p+axis,cm,r);
    if(left&&right)return (r-l)*.5;
    return left?raw-l:(right?r-raw:0);
}
float4 reproject(float2 pixel,float raw){
    const float z=viewDepth(raw);
    const float4 d=depthPoint(pixel,z);
    return z>0?float4(dot(ClipRow0,d),dot(ClipRow1,d),dot(ClipRow2,d),dot(ClipRow3,d)):float4(0,0,0,0);
}
[maxvertexcount(32)]
void GSProject(point SourcePoint input[1], inout TriangleStream<SourcePoint> dst){
    [unroll]for(uint sy=0;sy<2;++sy)[unroll]for(uint sx=0;sx<4;++sx){
        SourcePoint p=input[0];p.source+=uint2(sx,sy);
        if(any(float2(p.source)>=Rect.zw))continue;
        const int3 px=int3(p.source,0);
        if(LinearAlbedoCoverage.Load(px).a<0.09)continue;
        const float raw=GlDepth.Load(px),cm=viewDepth(raw);
        if(!(cm>0&&cm<12000))continue;
        const float2 c=float2(p.source)+0.5;
        const float dx=.57*slope(int2(p.source),int2(1,0),raw,cm),dy=.57*slope(int2(p.source),int2(0,1),raw,cm);
        const float4 a=reproject(c+float2(-.57,-.57),raw-dx-dy);
        const float4 b=reproject(c+float2( .57,-.57),raw+dx-dy);
        const float4 d=reproject(c+float2(-.57, .57),raw-dx+dy);
        const float4 e=reproject(c+float2( .57, .57),raw+dx+dy);
        if(min(min(a.w,b.w),min(d.w,e.w))<4)continue;
        p.pos=a;dst.Append(p);p.pos=b;dst.Append(p);p.pos=d;dst.Append(p);p.pos=e;dst.Append(p);
        dst.RestartStrip();
    }
}
PSOut PSProject(SourcePoint p){return shade(int3(p.source,0),p.pos.z,true);}
)hlsl";
} // namespace stage::surface
