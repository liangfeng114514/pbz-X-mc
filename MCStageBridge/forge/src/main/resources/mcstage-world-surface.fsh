#version 150
uniform sampler2D WorldColor, WorldDepth;
uniform ivec2 ImageSize;
uniform mat4 InverseProjection;
uniform mat3 InverseView;
uniform int DecodeColor;
out vec4 Albedo;
out vec4 Normal;
out float Depth;

bool present(vec4 c,float z) {
    return c.a>=0.09 && z>0.0 && z<1.0;
}
vec3 viewPosition(ivec2 p,float z) {
    vec2 ndc=(vec2(p)+0.5)/vec2(ImageSize)*2.0-1.0;
    vec4 q=InverseProjection*vec4(ndc,z*2.0-1.0,1.0);
    return q.xyz/q.w;
}
bool neighbor(ivec2 p,vec3 center,out vec3 delta) {
    delta=vec3(0.0);
    if(any(lessThan(p,ivec2(0))) || any(greaterThanEqual(p,ImageSize))) return false;
    float z=texelFetch(WorldDepth,p,0).r;
    if(!present(texelFetch(WorldColor,p,0),z))return false;
    delta=viewPosition(p,z)-center;
    // Don't build a normal across a separate surface behind the silhouette.
    return dot(delta,delta)>1e-12 && abs(delta.z)<max(0.012,abs(center.z)*0.035);
}
vec3 edgeVector(ivec2 p,ivec2 stepDirection,vec3 center) {
    vec3 a,b;
    bool neg=neighbor(p-stepDirection,center,a),pos=neighbor(p+stepDirection,center,b);
    if(neg && (!pos || abs(a.z)<abs(b.z)))return -a;
    return pos?b:vec3(0.0);
}
vec3 srgb(vec3 c) {
    return mix(c/12.92,pow((c+0.055)/1.055,vec3(2.4)),step(vec3(0.04045),c));
}
void main() {
    ivec2 p=ivec2(gl_FragCoord.xy);
    Albedo=vec4(0.0);Normal=vec4(0.0);Depth=0.0;
    vec4 col=texelFetch(WorldColor,p,0);
    float z=texelFetch(WorldDepth,p,0).r;
    if(!present(col,z))return; // No invented depth for particles over clear sky.
    vec3 center=viewPosition(p,z);
    if(any(isnan(center)) || any(isinf(center)))return;
    vec3 n=cross(edgeVector(p,ivec2(1,0),center),edgeVector(p,ivec2(0,1),center));
    float q=dot(n,n);
    // A one-pixel silhouette has no reliable depth derivative: face that isolated covered pixel to the camera.
    n=q>1e-16 ? n*inversesqrt(q) : vec3(0.0,0.0,1.0);
    if(dot(n,center)>0.0)n=-n;
    vec3 w=InverseView*n;
    float w2=dot(w,w);
    if(!(w2>0.9 && w2<1.1))return;
    vec3 rgb=clamp(col.rgb,0.0,1.0);
    Albedo=vec4(DecodeColor!=0?srgb(rgb):rgb,1.0);
    Normal=vec4(w*inversesqrt(w2),1.0);Depth=z;
}
