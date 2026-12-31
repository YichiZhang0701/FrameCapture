// Test-only moving high-detail surface to exercise inter-frame compression.
cbuffer Test : register(b0) { float frame; float width; float height; float unused; }
float random(float2 p) {
    float3 h = frac(float3(p.xyx) * .1031);
    h += dot(h, h.yzx + 33.33);
    return frac((h.x + h.y) * h.z);
}
float noise(float2 p) {
    float2 i=floor(p), d=frac(p);
    d=d*d*(3-2*d);
    return lerp(lerp(random(i),random(i+float2(1,0)),d.x),
                lerp(random(i+float2(0,1)),random(i+1),d.x),d.y);
}
float4 scrolling(float4 pixel:SV_Position) : SV_TARGET {
    float t=frame/120;
    float2 p=(pixel.xy-float2(width,height)*.5);
    float angle=.23*sin(.72*t);
    float2 dir=float2(cos(angle),sin(angle));
    p=float2(dot(p,dir),dot(p,float2(-dir.y,dir.x)));
    p+=float2(305*t,102*sin(t));
    float s=.46*noise(p/150) +.25*noise(p/47)+ .14*noise(p/17)+.075*noise(p/7)+.075*noise(p/1.7);
    float3 rgb=lerp(float3(.02,.10,.20),float3(.30,.69,.83),saturate((s-.12)*2.4));
    rgb=lerp(rgb,float3(.82,.86,.62),smoothstep(.46,.58,s));
    rgb=lerp(rgb,float3(.02,.24,.13),smoothstep(.56,.74,s));
    float grid=abs(frac(10*s)-.5);
    rgb*=.81+.19*smoothstep(0,.12,grid);
    return float4(rgb,1);
}
