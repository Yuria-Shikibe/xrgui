module msdf_error_correct_comp;

import msdf_common;

[[vk::binding(0, 0)]] StructuredBuffer<GpuJob> jobs;
[[vk::binding(1, 0)]] StructuredBuffer<GpuContour> contours;
[[vk::binding(2, 0)]] StructuredBuffer<GpuEdge> edges;
[[vk::binding(3, 0)]] StructuredBuffer<GpuCorner> corners;
[[vk::binding(4, 0)]] RWStructuredBuffer<float4> raw_sdf;
[[vk::binding(5, 0)]] RWStructuredBuffer<uint> stencil;
[[vk::binding(6, 0)]] [[vk::image_format("rgba8")]] RWTexture2D<float4> dst_image;

[[vk::push_constant]] MsdfPushConstants pc;

static const float ARTIFACT_T_EPSILON = 0.01f;
static const float PROTECTION_RADIUS_TOLERANCE = 1.001f;
static const uint CLASSIFIER_CANDIDATE = 1u;
static const uint CLASSIFIER_ARTIFACT = 2u;

[ForceInline]
float4 load_raw(GpuJob job, int x, int y) {
    return raw_sdf[job.raw_offset + uint(y) * job.width + uint(x)];
}

uint edge_between_texels(float3 a, float3 b) {
    uint mask = 0u;
    for (int ch = 0; ch < 3; ++ch) {
        float da = a[ch];
        float db = b[ch];
        float denom = da - db;
        if (denom != 0.0f) {
            float t = (da - 0.5f) / denom;
            if (t > 0.0f && t < 1.0f) {
                float3 c = lerp(a, b, t);
                if (median3(c) == c[ch]) mask |= (1u << uint(ch));
            }
        }
    }
    return mask;
}

[ForceInline]
bool is_extreme_protected(float3 msd, float m, uint mask) {
    return ((mask & EDGE_COLOR_RED) != 0u && msd.r != m) ||
           ((mask & EDGE_COLOR_GREEN) != 0u && msd.g != m) ||
           ((mask & EDGE_COLOR_BLUE) != 0u && msd.b != m);
}

bool compute_edge_protected(GpuJob job, int x, int y, float3 c, float cm) {
    static const int2 offsets[8] = {
        int2(-1, 0), int2(1, 0), int2(0, -1), int2(0, 1),
        int2(-1, -1), int2(1, 1), int2(1, -1), int2(-1, 1)
    };
    float h_rad = PROTECTION_RADIUS_TOLERANCE * job.inv_range_x;
    float v_rad = PROTECTION_RADIUS_TOLERANCE * job.inv_range_y;
    float d_rad = PROTECTION_RADIUS_TOLERANCE * sqrt(job.inv_range_x * job.inv_range_x + job.inv_range_y * job.inv_range_y);

    for (int i = 0; i < 8; ++i) {
        int nx = x + offsets[i].x;
        int ny = y + offsets[i].y;
        if (nx < 0 || ny < 0 || nx >= int(job.width) || ny >= int(job.height)) continue;
        float rad = (i < 2) ? h_rad : ((i < 4) ? v_rad : d_rad);
        float3 n = load_raw(job, nx, ny).rgb;
        if (abs(cm - 0.5f) + abs(median3(n) - 0.5f) < rad) {
            if (is_extreme_protected(c, cm, edge_between_texels(c, n))) return true;
        }
    }
    return false;
}

float3 sample_raw_bilinear(GpuJob job, float2 coord) {
    float2 p = coord - float2(0.5f, 0.5f);
    int l = int(floor(p.x));
    int b = int(floor(p.y));
    float lr = p.x - float(l);
    float bt = p.y - float(b);
    int r = clamp(l + 1, 0, int(job.width) - 1);
    int t = clamp(b + 1, 0, int(job.height) - 1);
    l = clamp(l, 0, int(job.width) - 1);
    b = clamp(b, 0, int(job.height) - 1);
    float3 c00 = load_raw(job, l, b).rgb;
    float3 c10 = load_raw(job, r, b).rgb;
    float3 c01 = load_raw(job, l, t).rgb;
    float3 c11 = load_raw(job, r, t).rgb;
    return lerp(lerp(c00, c10, lr), lerp(c01, c11, lr), bt);
}

[ForceInline]
uint range_test(float span, bool protected_flag, float at, float bt, float xt, float am, float bm, float xm) {
    if ((am > 0.5f && bm > 0.5f && xm <= 0.5f) ||
        (am < 0.5f && bm < 0.5f && xm >= 0.5f) ||
        (!protected_flag && median3(am, bm, xm) != xm)) {
        float ax_span = (xt - at) * span;
        float bx_span = (bt - xt) * span;
        if (!(xm >= am - ax_span && xm <= am + ax_span && xm >= bm - bx_span && xm <= bm + bx_span)) {
            return CLASSIFIER_CANDIDATE | CLASSIFIER_ARTIFACT;
        }
        return CLASSIFIER_CANDIDATE;
    }
    return 0u;
}

bool evaluate_candidate(GpuJob job, int x, int y, float3 c, float2 dir, float t, uint flags, bool check_distance) {
    if ((flags & CLASSIFIER_ARTIFACT) != 0u) return true;
    if (!check_distance || (flags & CLASSIFIER_CANDIDATE) == 0u) return false;

    float2 t_vec = t * dir;
    float2 sdf_coord = float2(float(x) + 0.5f, float(y) + 0.5f) + t_vec;
    float3 old_msd = sample_raw_bilinear(job, sdf_coord);
    float a_weight = (1.0f - abs(t_vec.x)) * (1.0f - abs(t_vec.y));
    float a_psd = median3(c);
    float3 new_msd = old_msd + a_weight * (float3(a_psd, a_psd, a_psd) - c);

    float old_psd = median3(old_msd);
    float new_psd = median3(new_msd);
    float2 sample_p = sample_local_point(job, sdf_coord.x, sdf_coord.y);
    float ref_d = evaluate_psdf(job, sample_p, contours, edges);
    float ref_psd = job.mapping_scale * (ref_d + job.mapping_translate);

    return job.min_improve_ratio * abs(new_psd - ref_psd) < abs(old_psd - ref_psd);
}

bool detect_artifact(GpuJob job, int x, int y, float3 c, float cm, bool protected_flag, bool check_dist) {
    float h_span = job.min_deviation_ratio * job.inv_range_x;
    float v_span = job.min_deviation_ratio * job.inv_range_y;
    float d_span = job.min_deviation_ratio * sqrt(job.inv_range_x * job.inv_range_x + job.inv_range_y * job.inv_range_y);

    static const int2 lin_dirs[4] = { int2(-1, 0), int2(0, -1), int2(1, 0), int2(0, 1) };
    for (int d_idx = 0; d_idx < 4; ++d_idx) {
        int nx = x + lin_dirs[d_idx].x;
        int ny = y + lin_dirs[d_idx].y;
        if (nx < 0 || ny < 0 || nx >= int(job.width) || ny >= int(job.height)) continue;

        float3 nb = load_raw(job, nx, ny).rgb;
        float bm = median3(nb);
        if (abs(cm - 0.5f) < abs(bm - 0.5f)) continue;

        float span = (d_idx == 0 || d_idx == 2) ? h_span : v_span;
        float2 fdir = float2(lin_dirs[d_idx]);

        for (int p = 0; p < 3; ++p) {
            int c0 = p;
            int c1 = (p + 1) % 3;
            float d_a = c[c1] - c[c0];
            float d_b = nb[c1] - nb[c0];
            float denom = d_a - d_b;
            if (denom == 0.0f) continue;
            float t = d_a / denom;
            if (t > ARTIFACT_T_EPSILON && t < 1.0f - ARTIFACT_T_EPSILON) {
                float xm = median3(lerp(c, nb, t));
                uint flags = range_test(span, protected_flag, 0.0f, 1.0f, t, cm, bm, xm);
                if (evaluate_candidate(job, x, y, c, fdir, t, flags, check_dist)) return true;
            }
        }
    }

    static const int2 diag_dirs[4] = { int2(-1, -1), int2(1, -1), int2(-1, 1), int2(1, 1) };
    for (int d_idx = 0; d_idx < 4; ++d_idx) {
        int dx = diag_dirs[d_idx].x;
        int dy = diag_dirs[d_idx].y;
        int nx = x + dx;
        int ny = y + dy;
        if (nx < 0 || ny < 0 || nx >= int(job.width) || ny >= int(job.height)) continue;

        float3 b = load_raw(job, nx, y).rgb;
        float3 cc = load_raw(job, x, ny).rgb;
        float3 d = load_raw(job, nx, ny).rgb;
        float dm = median3(d);
        if (abs(cm - 0.5f) < abs(dm - 0.5f)) continue;

        float3 abc = c - b - cc;
        float3 l = -c - abc;
        float3 q = d + abc;
        float3 t_ex = float3(
            q.r != 0.0f ? (-0.5f * l.r / q.r) : -1.0f,
            q.g != 0.0f ? (-0.5f * l.g / q.g) : -1.0f,
            q.b != 0.0f ? (-0.5f * l.b / q.b) : -1.0f
        );
        float2 fdir = float2(dx, dy);

        for (int p = 0; p < 3; ++p) {
            int c0 = p;
            int c1 = (p + 1) % 3;
            float d_a = c[c1] - c[c0];
            float d_bc = (b[c1] - b[c0]) + (cc[c1] - cc[c0]);
            float d_d = d[c1] - d[c0];
            float t_ex0 = t_ex[c0];
            float t_ex1 = t_ex[c1];

            float roots[3];
            int solutions = solve_quadratic(roots, d_d - d_bc + d_a, d_bc - 2.0f * d_a, d_a);
            for (int i = 0; i < solutions; ++i) {
                float t = roots[i];
                if (t > ARTIFACT_T_EPSILON && t < 1.0f - ARTIFACT_T_EPSILON) {
                    float xm = median3(t * (t * q + l) + c);
                    uint flags = range_test(d_span, protected_flag, 0.0f, 1.0f, t, cm, dm, xm);
                    if (t_ex0 > 0.0f && t_ex0 < 1.0f) {
                        float em = median3(t_ex0 * (t_ex0 * q + l) + c);
                        if (t_ex0 > t) flags |= range_test(d_span, protected_flag, 0.0f, t_ex0, t, cm, em, xm);
                        else           flags |= range_test(d_span, protected_flag, t_ex0, 1.0f, t, em, dm, xm);
                    }
                    if (t_ex1 > 0.0f && t_ex1 < 1.0f) {
                        float em = median3(t_ex1 * (t_ex1 * q + l) + c);
                        if (t_ex1 > t) flags |= range_test(d_span, protected_flag, 0.0f, t_ex1, t, cm, em, xm);
                        else           flags |= range_test(d_span, protected_flag, t_ex1, 1.0f, t, em, dm, xm);
                    }
                    if (evaluate_candidate(job, x, y, c, fdir, t, flags, check_dist)) return true;
                }
            }
        }
    }
    return false;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 tid : SV_DispatchThreadID) {
    uint job_idx = tid.z;
    if (job_idx >= pc.job_count) return;

    GpuJob job = jobs[job_idx];
    if (!job_needs_error_correction(job)) return;

    uint x = tid.x;
    uint y = tid.y;
    if (x >= job.width || y >= job.height) return;

    int ix = int(x);
    int iy = int(y);
    float4 val = load_raw(job, ix, iy);
    float cm = median3(val.rgb);
    uint ec_mode = job_ec_mode(job);
    uint dist_mode = job_dist_check_mode(job);

    bool protected_flag = false;
    if (ec_mode == EC_MODE_EDGE_ONLY) {
        protected_flag = true;
    } else if (ec_mode == EC_MODE_EDGE_PRIORITY) {
        uint st = stencil[job.raw_offset + y * job.width + x];
        protected_flag = ((st & STENCIL_PROTECTED) != 0u) || compute_edge_protected(job, ix, iy, val.rgb, cm);
    }

    bool is_error = false;
    if (dist_mode == DIST_CHECK_NONE) {
        is_error = detect_artifact(job, ix, iy, val.rgb, cm, protected_flag, false);
    } else if (dist_mode == DIST_CHECK_AT_EDGE) {
        if (ec_mode != EC_MODE_EDGE_ONLY) {
            is_error = detect_artifact(job, ix, iy, val.rgb, cm, protected_flag, false);
        }
        if (!is_error) {
            is_error = detect_artifact(job, ix, iy, val.rgb, cm, true, true);
        }
    } else {
        is_error = detect_artifact(job, ix, iy, val.rgb, cm, protected_flag, true);
    }

    if (is_error) {
        val.rgb = float3(cm, cm, cm);
    }

    int2 dst_coord = int2(job.dst_x + x, job.dst_y + y);
    dst_image[dst_coord] = quantize_rgba8(val);
}
