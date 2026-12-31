// Full-screen triangle, no geometry buffers. Crop in screen pixels before
// conversion. WGC supplies sRGB-like BGRA in SDR. All NV12 writes stay on GPU.
Texture2D<float4> desktop : register(t0);
SamplerState linearClamp : register(s0);
cbuffer Input : register(b0) {
    float2 origin;
    float2 inverseSize;
    float2 clickPoint;
    float radius;
    float opacity;
    float2 area;
    float2 padding;
};
float4 vertex(uint id : SV_VertexID) : SV_Position {
    return float4(id==1?3:-1, id==2?-3:1, 0, 1);
}
float3 sampleDesktop(float2 xy) {
    float3 rgb = desktop.SampleLevel(linearClamp,(xy+origin)*inverseSize,0).rgb;
    [branch] if (opacity > 0) {
        float delta = abs(length(xy-clickPoint)-radius);
        rgb = lerp(rgb,float3(0.10,0.08,0.02),saturate(3.35-delta)*opacity*0.55);
        rgb = lerp(rgb,float3(1,0.77,0.14),saturate(2.2-delta)*opacity);
    }
    return rgb;
}
float y709(float3 rgb) { return dot(rgb,float3(0.2126,0.7152,0.0722)); }
float luma(float4 p : SV_Position) : SV_TARGET {
    return (16+219*y709(sampleDesktop(p.xy)))/255;
}
float2 chroma(float4 p : SV_Position) : SV_TARGET {
    // At the centre of a 2x2 block, bilinear filtering averages all four pixels.
    float3 rgb=sampleDesktop(p.xy*2);
    return (128+224*(rgb.br-y709(rgb))/float2(1.8556,1.5748))/255;
}
float4 preview(float4 p : SV_Position) : SV_TARGET {
    return float4(sampleDesktop(p.xy*area/float2(156,88)),1);
}
