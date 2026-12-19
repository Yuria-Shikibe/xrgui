import post_process_lib;
import general_lib;

[[vk::constant_id(0)]] const int IS_PURE_BLUR = 0;
[[vk::binding(0, 0)]] Sampler2D base;
[[vk::binding(1, 0)]] Sampler2D coarse;
[[vk::binding(2, 0)]] restrict WTexture2D target;
struct BloomParams {
    float scale;
    float strength_src;
    float strength_dst;
    float mix_factor;
};
[[vk::binding(3, 0)]] ConstantBuffer<BloomParams> params;
struct DispatchParams { uint2 extent; };
[[vk::push_constant]] DispatchParams dispatch;

[shader("compute")]
[numthreads(16, 16, 1)]
void main(uint3 thread : SV_DispatchThreadID) {
    if (any(thread.xy >= dispatch.extent)) return;
    float2 inverse_extent = rcp(float2(dispatch.extent));
    float2 uv = (float2(thread.xy) + 0.5) * inverse_extent;
    float4 destination = 0;
    if (IS_PURE_BLUR != 0) {
        [unroll] for (int y = -1; y <= 1; ++y) {
            [unroll] for (int x = -1; x <= 1; ++x) {
                float weight = (x == 0 ? 2 : 1) * (y == 0 ? 2 : 1);
                destination += base.SampleLevel(uv + float2(x, y) * params.scale * inverse_extent * 0.5, 0) * weight;
            }
        }
        destination /= 16;
    } else {
        float2 offset = inverse_extent * params.scale * 0.25;
        destination = (base.SampleLevel(uv + float2(-offset.x, -offset.y), 0)
            + base.SampleLevel(uv + float2(offset.x, -offset.y), 0)
            + base.SampleLevel(uv + float2(-offset.x, offset.y), 0)
            + base.SampleLevel(uv + offset, 0)) * 0.25;
    }
    float4 source = coarse.SampleLevel(uv, 0);
    float4 color;
    if (IS_PURE_BLUR != 0) {
        color = lerp(source * params.strength_src, destination * params.strength_dst, params.mix_factor);
    } else {
        source.rgb *= params.strength_src;
        destination.rgb *= params.strength_dst;
        float4 screen = float4(1 - (1 - source.rgb) * (1 - destination.rgb), (source.a + destination.a) * 0.65);
        color = lerp(source + destination, screen, params.mix_factor);
    }
    target.Store(thread.xy, color);
}
