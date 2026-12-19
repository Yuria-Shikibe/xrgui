module msdf_protect_corners_comp;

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
[numthreads(64, 1, 1)]
void main(uint3 tid : SV_DispatchThreadID) {
    uint idx = tid.x;
    if (idx >= pc.corner_count) return;

    GpuCorner corner = corners[idx];
    if (corner.job_index >= pc.job_count) return;
    GpuJob job = jobs[corner.job_index];

    int l = corner.texel_x;
    int b = corner.texel_y;
    int r = l + 1;
    int t = b + 1;
    int w = int(job.width);
    int h = int(job.height);

    if (l < w && b < h && r >= 0 && t >= 0) {
        uint dummy;
        if (l >= 0 && b >= 0) InterlockedOr(stencil[job.raw_offset + uint(b) * job.width + uint(l)], STENCIL_PROTECTED, dummy);
        if (r < w && b >= 0)  InterlockedOr(stencil[job.raw_offset + uint(b) * job.width + uint(r)], STENCIL_PROTECTED, dummy);
        if (l >= 0 && t < h)  InterlockedOr(stencil[job.raw_offset + uint(t) * job.width + uint(l)], STENCIL_PROTECTED, dummy);
        if (r < w && t < h)   InterlockedOr(stencil[job.raw_offset + uint(t) * job.width + uint(r)], STENCIL_PROTECTED, dummy);
    }
}
