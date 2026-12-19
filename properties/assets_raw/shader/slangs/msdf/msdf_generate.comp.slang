module msdf_generate_comp;

import msdf_common;

[[vk::binding(0, 0)]] StructuredBuffer<GpuJob> jobs;
[[vk::binding(1, 0)]] StructuredBuffer<GpuContour> contours;
[[vk::binding(2, 0)]] StructuredBuffer<GpuEdge> edges;
[[vk::binding(3, 0)]] StructuredBuffer<GpuCorner> corners;
[[vk::binding(4, 0)]] RWStructuredBuffer<float4> raw_sdf;
[[vk::binding(5, 0)]] RWStructuredBuffer<uint> stencil;
[[vk::binding(6, 0)]] [[vk::image_format("rgba8")]] RWTexture2D<float4> dst_image;

[[vk::push_constant]] MsdfPushConstants pc;

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 tid : SV_DispatchThreadID) {
    uint job_idx = tid.z;
    if (job_idx >= pc.job_count) return;

    GpuJob job = jobs[job_idx];
    uint x = tid.x;
    uint y = tid.y;
    if (x >= job.padded_width || y >= job.padded_height) return;

    int2 dst_coord = int2(job.dst_x + x, job.dst_y + y);

    if (x >= job.width || y >= job.height) {
        dst_image[dst_coord] = unpack_rgba8(job.padding_rgba);
        return;
    }

    float2 p = sample_local_point(job, float(x) + 0.5f, float(y) + 0.5f);
    uint mode = job_field_mode(job);
    float4 mapped = float4(0.0f, 0.0f, 0.0f, 1.0f);

    if (mode == FIELD_MODE_SDF) {
        float d = evaluate_sdf(job, p, contours, edges);
        float m = job.mapping_scale * (d + job.mapping_translate);
        mapped = float4(m, m, m, 1.0f);
    } else if (mode == FIELD_MODE_PSDF) {
        float d = evaluate_psdf(job, p, contours, edges);
        float m = job.mapping_scale * (d + job.mapping_translate);
        mapped = float4(m, m, m, 1.0f);
    } else {
        float4 d = evaluate_msdf_or_mtsdf(job, p, contours, edges);
        mapped = float4(
            job.mapping_scale * (d.r + job.mapping_translate),
            job.mapping_scale * (d.g + job.mapping_translate),
            job.mapping_scale * (d.b + job.mapping_translate),
            mode == FIELD_MODE_MTSDF ? (job.mapping_scale * (d.a + job.mapping_translate)) : 1.0f
        );
    }

    uint pixel_idx = job.raw_offset + y * job.width + x;
    raw_sdf[pixel_idx] = mapped;

    if (!job_needs_error_correction(job)) {
        dst_image[dst_coord] = quantize_rgba8(mapped);
    }
}
