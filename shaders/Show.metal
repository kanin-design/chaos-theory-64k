#include <metal_stdlib>
using namespace metal;

struct Vertex { packed_float3 pos; packed_float2 uv; packed_uint3 attributes; };
struct Light { float4 position,diffuse,ambient; };
struct State {
    float4x4 model,projection,normal;
    float4 tint,tex;
    int4 flags;
    float threshold;
    Light lights[2];
};
struct Out {
    float4 p [[position]];
    float4 color;
    float2 uv,uv2;
    float fog;
};
vertex Out shape(uint index [[vertex_id]],device const Vertex* vertices [[buffer(0)]],constant State& s [[buffer(1)]]){
    device const uint* indices=(device const uint*)vertices;
    uint offset=s.flags.y&~7;
    Vertex v=vertices[offset?indices[offset+index]:index];
    float4 p=s.model*float4(float3(v.pos),1.);
    float4 clip=s.projection*p;
    clip.z=(clip.z+clip.w)*.5;
    uint3 bits=v.attributes;
    float4 col=s.tint*((s.flags.x||s.flags.y)?float4(255.):float4(as_type<uchar4>(bits.z)))/255.;
    float2 uv=v.uv;
    if(s.flags.x||(s.flags.y&2)){
        float3 n=normalize((s.normal*float4(as_type<float3>(bits),0.)).xyz+float3(1.e-19));
        if(s.flags.x){
            float3 diffuse=0.,ambient=.2;
            for(int i=0;i<s.flags.x;i++){
                Light l=s.lights[i];
                float3 ray=l.position.xyz-p.xyz*l.position.w;
                float3 dir=ray/max(length(ray),1.e-7f);
                diffuse+=l.diffuse.rgb*max(0.f,dot(n,dir));
                ambient+=l.ambient.rgb;
            }
            col.rgb=saturate(col.rgb*diffuse+ambient*.2f);
        }
        if((s.flags.y&2)){
            float3 r=reflect(normalize(p.xyz),n)+float3(0,0,1);
            uv=.5+.5*r.xy/max(length(r),1.e-7f);
        }
    }
    return {clip,col,uv,as_type<float2>(bits.xy),s.tex.w};
}
struct Surface { float4 tex; int4 flags; float threshold; };
fragment float4 shade(Out v [[stage_in]],constant Surface& s [[buffer(1)]],
                      texture2d<float> a [[texture(0)]],texture2d<float> b [[texture(1)]]){
    constexpr sampler wrap(address::repeat,filter::linear,mip_filter::linear);
    constexpr sampler edge(address::clamp_to_edge,filter::linear);
    float4 c=v.color;
    if(s.flags.z){
        if(s.tex.x>0.)c.rgb*=a.sample(edge,float2(v.uv.x*s.tex.x,1.-v.uv.y*s.tex.y)).rgb;
        else c*=a.sample(wrap,v.uv);
    }
    if(s.flags.w){
        float3 x=b.sample(edge,float2(v.uv2.x*s.tex.x,1.-v.uv2.y*s.tex.y)).rgb;
        if(s.flags.w==1)c.rgb*=x;
        else if(s.flags.w==2)c.rgb=saturate(c.rgb+x);
        else c.rgb=mix(c.rgb,x,.5);
    }
    if(c.a<s.threshold)discard_fragment();
    return float4(mix(s.tex.zzz,c.rgb,v.fog),c.a);
}
struct Screen { float4 p [[position]];float2 uv; };
vertex Screen screen(uint i [[vertex_id]]){
    float2 q=float2((i<<1)&2,i&2);
    return {float4(q*float2(2,-2)+float2(-1,1),0,1),q};
}
fragment half4 present(Screen v [[stage_in]],texture2d<half> image [[texture(0)]]){
    constexpr sampler edge(address::clamp_to_edge,filter::linear);
    return half4(image.sample(edge,v.uv).rgb,1.);
}
