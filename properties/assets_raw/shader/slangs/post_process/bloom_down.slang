import post_process_lib;
import general_lib;

[[vk::constant_id(0)]] const int IS_PURE_BLUR = 0;
[[vk::binding(0, 0)]] Sampler2D source;
[[vk::binding(1, 0)]] restrict WTexture2D target;

struct BloomParams {
    float scale;
    float strength_src;
    float strength_dst;
    float mix_factor;
};
[[vk::binding(2, 0)]] ConstantBuffer<BloomParams> params;
struct DispatchParams { uint2 extent; uint first_layer; };
[[vk::push_constant]] DispatchParams dispatch;

[shader("compute")]
[numthreads(16, 16, 1)]
void main(uint3 thread : SV_DispatchThreadID) {
    if (any(thread.xy >= dispatch.extent)) return;
    float2 inverse_extent = rcp(float2(dispatch.extent));
    float2 uv = (float2(thread.xy) + 0.5) * inverse_extent;
    float4 color = 0;
    if (dispatch.first_layer != 0) {
        float weight = 0;
        [unroll] for (int y = -1; y <= 1; ++y) {
            [unroll] for (int x = -1; x <= 1; ++x) {
                float4 value = source.SampleLevel(uv + float2(x, y) * params.scale * inverse_extent * 2, 0);
                float kernel = (x == 0 ? 2 : 1) * (y == 0 ? 2 : 1);
                float w = IS_PURE_BLUR != 0 ? kernel : kernel / (1 + pp::luma(value));
                color += value * w;
                weight += w;
            }
        }
        color /= weight;
    } else {
        float2 offset = inverse_extent * params.scale;
        color = (source.SampleLevel(uv + float2(-offset.x, -offset.y), 0)
            + source.SampleLevel(uv + float2(offset.x, -offset.y), 0)
            + source.SampleLevel(uv + float2(-offset.x, offset.y), 0)
            + source.SampleLevel(uv + offset, 0)) * 0.25;
    }
    target.Store(thread.xy, color);
}
