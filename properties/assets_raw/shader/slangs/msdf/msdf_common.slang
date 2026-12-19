module msdf_common;

public static const uint JOB_FLAG_MODE_MASK = 0x3u;
public static const uint JOB_FLAG_OVERLAP_BIT = 1u << 2u;
public static const uint JOB_FLAG_EC_MODE_SHIFT = 3u;
public static const uint JOB_FLAG_EC_MODE_MASK = 0x3u << 3u;
public static const uint JOB_FLAG_DIST_CHECK_SHIFT = 5u;
public static const uint JOB_FLAG_DIST_CHECK_MASK = 0x3u << 5u;
public static const uint JOB_FLAG_FLIP_Y_BIT = 1u << 7u;

public static const uint FIELD_MODE_SDF = 0u;
public static const uint FIELD_MODE_PSDF = 1u;
public static const uint FIELD_MODE_MSDF = 2u;
public static const uint FIELD_MODE_MTSDF = 3u;

public static const uint EC_MODE_DISABLED = 0u;
public static const uint EC_MODE_INDISCRIMINATE = 1u;
public static const uint EC_MODE_EDGE_PRIORITY = 2u;
public static const uint EC_MODE_EDGE_ONLY = 3u;

public static const uint DIST_CHECK_NONE = 0u;
public static const uint DIST_CHECK_AT_EDGE = 1u;
public static const uint DIST_CHECK_ALWAYS = 2u;

public static const uint EDGE_COLOR_RED = 1u;
public static const uint EDGE_COLOR_GREEN = 2u;
public static const uint EDGE_COLOR_BLUE = 4u;

public static const uint STENCIL_PROTECTED = 2u;

public static const float LARGE_DISTANCE = 1e30f;
public static const float PI_F = 3.14159265358979323846f;
public static const int CUBIC_SEARCH_STARTS = 4;
public static const int CUBIC_SEARCH_STEPS = 4;

public struct GpuEdge {
    public float2 p0;
    public float2 p1;
    public float2 p2;
    public float2 p3;
    public uint type;   // 1 = linear, 2 = quadratic, 3 = cubic
    public uint color;  // bitmask
    public uint pad0;
    public uint pad1;
};

public struct GpuContour {
    public uint edge_offset;
    public uint edge_count;
    public int winding;
    public uint pad;
};

public struct GpuCorner {
    public int texel_x;
    public int texel_y;
    public uint job_index;
    public uint pad;
};

public struct GpuJob {
    public uint dst_x;
    public uint dst_y;
    public uint width;
    public uint height;

    public uint padded_width;
    public uint padded_height;
    public uint contour_offset;
    public uint contour_count;

    public uint raw_offset;
    public uint flags;
    public uint padding_rgba;
    public uint pad0;

    public float step_x;
    public float step_y;
    public float mapping_scale;
    public float mapping_translate;

    public float inv_range_x;
    public float inv_range_y;
    public float min_deviation_ratio;
    public float min_improve_ratio;
};

public struct MsdfPushConstants {
    public uint job_count;
    public uint corner_count;
};

[ForceInline]
public uint job_field_mode(GpuJob job) {
    return job.flags & JOB_FLAG_MODE_MASK;
}

[ForceInline]
public bool job_overlap_support(GpuJob job) {
    return (job.flags & JOB_FLAG_OVERLAP_BIT) != 0u;
}

[ForceInline]
public uint job_ec_mode(GpuJob job) {
    return (job.flags & JOB_FLAG_EC_MODE_MASK) >> JOB_FLAG_EC_MODE_SHIFT;
}

[ForceInline]
public uint job_dist_check_mode(GpuJob job) {
    return (job.flags & JOB_FLAG_DIST_CHECK_MASK) >> JOB_FLAG_DIST_CHECK_SHIFT;
}

[ForceInline]
public bool job_flip_y(GpuJob job) {
    return (job.flags & JOB_FLAG_FLIP_Y_BIT) != 0u;
}

[ForceInline]
public bool job_needs_error_correction(GpuJob job) {
    uint m = job_field_mode(job);
    return (m == FIELD_MODE_MSDF || m == FIELD_MODE_MTSDF) && job_ec_mode(job) != EC_MODE_DISABLED;
}

[ForceInline]
public float4 unpack_rgba8(uint packed) {
    return float4(
        float(packed & 0xFFu) / 255.0f,
        float((packed >> 8u) & 0xFFu) / 255.0f,
        float((packed >> 16u) & 0xFFu) / 255.0f,
        float((packed >> 24u) & 0xFFu) / 255.0f
    );
}

[ForceInline]
public float quantize_unorm8(float v) {
    float c = clamp(v, 0.0f, 1.0f);
    return floor(c * 255.0f + 0.5f) / 255.0f;
}

[ForceInline]
public float4 quantize_rgba8(float4 v) {
    return float4(
        quantize_unorm8(v.r),
        quantize_unorm8(v.g),
        quantize_unorm8(v.b),
        quantize_unorm8(v.a)
    );
}

[ForceInline]
public float median3(float a, float b, float c) {
    return max(min(a, b), min(max(a, b), c));
}

[ForceInline]
public float median3(float3 v) {
    return median3(v.x, v.y, v.z);
}

[ForceInline]
public float non_zero_sign(float n) {
    return n > 0.0f ? 1.0f : -1.0f;
}

[ForceInline]
public float cross2(float2 a, float2 b) {
    return a.x * b.y - a.y * b.x;
}

[ForceInline]
public float2 safe_normalize(float2 v, bool allow_zero) {
    float len = length(v);
    if (len > 0.0f) return v / len;
    return float2(0.0f, allow_zero ? 0.0f : 1.0f);
}

[ForceInline]
public float2 orthonormal_neg(float2 v) {
    float len = length(v);
    if (len > 0.0f) return float2(v.y / len, -v.x / len);
    return float2(0.0f, -1.0f);
}

[ForceInline]
public float2 sample_local_point(GpuJob job, float sx, float sy) {
    float y_eff = job_flip_y(job) ? (float(job.height) - sy) : sy;
    return float2(
        (sx - 0.5f * float(job.width)) * job.step_x,
        (y_eff - 0.5f * float(job.height)) * job.step_y
    );
}

public int solve_quadratic(out float x[3], float a, float b, float c) {
    x[0] = 0.0f; x[1] = 0.0f; x[2] = 0.0f;
    if (a == 0.0f || abs(b) > 1e6f * abs(a)) {
        if (b == 0.0f) return 0;
        x[0] = -c / b;
        return 1;
    }
    float dscr = b * b - 4.0f * a * c;
    if (dscr > 0.0f) {
        float s = sqrt(dscr);
        x[0] = (-b + s) / (2.0f * a);
        x[1] = (-b - s) / (2.0f * a);
        return 2;
    } else if (dscr == 0.0f) {
        x[0] = -b / (2.0f * a);
        return 1;
    }
    return 0;
}

public int solve_cubic_normed(out float x[3], float a, float b, float c) {
    x[0] = 0.0f; x[1] = 0.0f; x[2] = 0.0f;
    float a2 = a * a;
    float q = (1.0f / 9.0f) * (a2 - 3.0f * b);
    float r = (1.0f / 54.0f) * (a * (2.0f * a2 - 9.0f * b) + 27.0f * c);
    float r2 = r * r;
    float q3 = q * q * q;
    a *= (1.0f / 3.0f);
    if (r2 < q3) {
        float t = clamp(r / sqrt(q3), -1.0f, 1.0f);
        t = acos(t);
        q = -2.0f * sqrt(q);
        x[0] = q * cos((1.0f / 3.0f) * t) - a;
        x[1] = q * cos((1.0f / 3.0f) * (t + 2.0f * PI_F)) - a;
        x[2] = q * cos((1.0f / 3.0f) * (t - 2.0f * PI_F)) - a;
        return 3;
    } else {
        float u = (r < 0.0f ? 1.0f : -1.0f) * pow(abs(r) + sqrt(max(r2 - q3, 0.0f)), 1.0f / 3.0f);
        float v = (u == 0.0f) ? 0.0f : q / u;
        x[0] = (u + v) - a;
        if (u == v || abs(u - v) < 1e-6f * abs(u + v)) {
            x[1] = -0.5f * (u + v) - a;
            return 2;
        }
        return 1;
    }
}

public int solve_cubic(out float x[3], float a, float b, float c, float d) {
    if (a != 0.0f) {
        float bn = b / a;
        if (abs(bn) < 1e4f) {
            return solve_cubic_normed(x, bn, c / a, d / a);
        }
    }
    return solve_quadratic(x, b, c, d);
}

public struct SignedDist {
    public float distance;
    public float dot_val;
};

[ForceInline]
public SignedDist make_inf_signed_dist() {
    SignedDist s;
    s.distance = -LARGE_DISTANCE;
    s.dot_val = 0.0f;
    return s;
}

[ForceInline]
public bool sd_less(SignedDist a, SignedDist b) {
    float aa = abs(a.distance);
    float bb = abs(b.distance);
    return aa < bb || (aa == bb && a.dot_val < b.dot_val);
}

[ForceInline]
public float2 edge_point_start(GpuEdge e) {
    return e.p0;
}

[ForceInline]
public float2 edge_point_end(GpuEdge e) {
    if (e.type == 1u) return e.p1;
    if (e.type == 2u) return e.p2;
    return e.p3;
}

[ForceInline]
public float2 edge_direction_start(GpuEdge e) {
    if (e.type == 1u) return e.p1 - e.p0;
    float2 t = e.p1 - e.p0;
    return (t.x == 0.0f && t.y == 0.0f) ? (e.p2 - e.p0) : t;
}

[ForceInline]
public float2 edge_direction_end(GpuEdge e) {
    if (e.type == 1u) return e.p1 - e.p0;
    if (e.type == 2u) {
        float2 t = e.p2 - e.p1;
        return (t.x == 0.0f && t.y == 0.0f) ? (e.p2 - e.p0) : t;
    }
    float2 t = e.p3 - e.p2;
    return (t.x == 0.0f && t.y == 0.0f) ? (e.p3 - e.p1) : t;
}

public SignedDist edge_signed_distance(GpuEdge e, float2 origin, out float param) {
    if (e.type == 1u) {
        float2 aq = origin - e.p0;
        float2 ab = e.p1 - e.p0;
        float denom = dot(ab, ab);
        param = denom > 0.0f ? (dot(aq, ab) / denom) : 0.0f;
        float2 eq = (param > 0.5f ? e.p1 : e.p0) - origin;
        float endpoint_dist = length(eq);
        if (param > 0.0f && param < 1.0f) {
            float ortho_dist = dot(orthonormal_neg(ab), aq);
            if (abs(ortho_dist) < endpoint_dist) {
                SignedDist s; s.distance = ortho_dist; s.dot_val = 0.0f;
                return s;
            }
        }
        SignedDist s;
        s.distance = non_zero_sign(cross2(aq, ab)) * endpoint_dist;
        s.dot_val = abs(dot(safe_normalize(ab, false), safe_normalize(eq, false)));
        return s;
    }

    if (e.type == 2u) {
        float2 qa = e.p0 - origin;
        float2 ab = e.p1 - e.p0;
        float2 br = e.p2 - e.p1 - ab;
        float a = dot(br, br);
        float b = 3.0f * dot(ab, br);
        float c = 2.0f * dot(ab, ab) + dot(qa, br);
        float d = dot(qa, ab);
        float t[3];
        int solutions = solve_cubic(t, a, b, c, d);

        float2 ep_dir = edge_direction_start(e);
        float min_dist = non_zero_sign(cross2(ep_dir, qa)) * length(qa);
        float ep_len2 = dot(ep_dir, ep_dir);
        param = ep_len2 > 0.0f ? (-dot(qa, ep_dir) / ep_len2) : 0.0f;
        {
            float2 qb = e.p2 - origin;
            float dist = length(qb);
            if (dist < abs(min_dist)) {
                ep_dir = edge_direction_end(e);
                min_dist = non_zero_sign(cross2(ep_dir, qb)) * dist;
                float len2 = dot(ep_dir, ep_dir);
                param = len2 > 0.0f ? (dot(origin - e.p1, ep_dir) / len2) : 1.0f;
            }
        }
        for (int i = 0; i < solutions; ++i) {
            if (t[i] > 0.0f && t[i] < 1.0f) {
                float2 qe = qa + 2.0f * t[i] * ab + t[i] * t[i] * br;
                float dist = length(qe);
                if (dist <= abs(min_dist)) {
                    min_dist = non_zero_sign(cross2(ab + t[i] * br, qe)) * dist;
                    param = t[i];
                }
            }
        }

        SignedDist s;
        s.distance = min_dist;
        if (param >= 0.0f && param <= 1.0f) {
            s.dot_val = 0.0f;
        } else if (param < 0.5f) {
            s.dot_val = abs(dot(safe_normalize(edge_direction_start(e), false), safe_normalize(qa, false)));
        } else {
            s.dot_val = abs(dot(safe_normalize(edge_direction_end(e), false), safe_normalize(e.p2 - origin, false)));
        }
        return s;
    }

    // Cubic segment
    float2 qa = e.p0 - origin;
    float2 ab = e.p1 - e.p0;
    float2 br = e.p2 - e.p1 - ab;
    float2 as_vec = (e.p3 - e.p2) - (e.p2 - e.p1) - br;

    float2 ep_dir = edge_direction_start(e);
    float min_dist = non_zero_sign(cross2(ep_dir, qa)) * length(qa);
    float ep_len2 = dot(ep_dir, ep_dir);
    param = ep_len2 > 0.0f ? (-dot(qa, ep_dir) / ep_len2) : 0.0f;
    {
        float2 qb = e.p3 - origin;
        float dist = length(qb);
        if (dist < abs(min_dist)) {
            ep_dir = edge_direction_end(e);
            min_dist = non_zero_sign(cross2(ep_dir, qb)) * dist;
            float len2 = dot(ep_dir, ep_dir);
            param = len2 > 0.0f ? (dot(ep_dir - qb, ep_dir) / len2) : 1.0f;
        }
    }

    for (int i = 0; i <= CUBIC_SEARCH_STARTS; ++i) {
        float t = float(i) / float(CUBIC_SEARCH_STARTS);
        float2 qe = qa + 3.0f * t * ab + 3.0f * t * t * br + t * t * t * as_vec;
        float2 d1 = 3.0f * ab + 6.0f * t * br + 3.0f * t * t * as_vec;
        float2 d2 = 6.0f * br + 6.0f * t * as_vec;
        float denom = dot(d1, d1) + dot(qe, d2);
        float improved_t = denom != 0.0f ? (t - dot(qe, d1) / denom) : -1.0f;
        if (improved_t > 0.0f && improved_t < 1.0f) {
            for (int step = 0; step < CUBIC_SEARCH_STEPS; ++step) {
                t = improved_t;
                qe = qa + 3.0f * t * ab + 3.0f * t * t * br + t * t * t * as_vec;
                d1 = 3.0f * ab + 6.0f * t * br + 3.0f * t * t * as_vec;
                if (step + 1 == CUBIC_SEARCH_STEPS) break;
                d2 = 6.0f * br + 6.0f * t * as_vec;
                denom = dot(d1, d1) + dot(qe, d2);
                improved_t = denom != 0.0f ? (t - dot(qe, d1) / denom) : -1.0f;
                if (!(improved_t > 0.0f && improved_t < 1.0f)) break;
            }
            float dist = length(qe);
            if (dist < abs(min_dist)) {
                min_dist = non_zero_sign(cross2(d1, qe)) * dist;
                param = t;
            }
        }
    }

    SignedDist s;
    s.distance = min_dist;
    if (param >= 0.0f && param <= 1.0f) {
        s.dot_val = 0.0f;
    } else if (param < 0.5f) {
        s.dot_val = abs(dot(safe_normalize(edge_direction_start(e), false), safe_normalize(qa, false)));
    } else {
        s.dot_val = abs(dot(safe_normalize(edge_direction_end(e), false), safe_normalize(e.p3 - origin, false)));
    }
    return s;
}

public void distance_to_perpendicular_distance(GpuEdge e, inout SignedDist distance, float2 origin, float param) {
    if (param < 0.0f) {
        float2 dir = safe_normalize(edge_direction_start(e), false);
        float2 aq = origin - edge_point_start(e);
        float ts = dot(aq, dir);
        if (ts < 0.0f) {
            float pd = cross2(aq, dir);
            if (abs(pd) <= abs(distance.distance)) {
                distance.distance = pd;
                distance.dot_val = 0.0f;
            }
        }
    } else if (param > 1.0f) {
        float2 dir = safe_normalize(edge_direction_end(e), false);
        float2 bq = origin - edge_point_end(e);
        float ts = dot(bq, dir);
        if (ts > 0.0f) {
            float pd = cross2(bq, dir);
            if (abs(pd) <= abs(distance.distance)) {
                distance.distance = pd;
                distance.dot_val = 0.0f;
            }
        }
    }
}

public struct PerpChannel {
    public SignedDist min_true;
    public float min_neg_perp;
    public float min_pos_perp;
    public int near_edge_idx;
    public float near_edge_param;
};

[ForceInline]
public PerpChannel make_perp_channel() {
    PerpChannel ch;
    ch.min_true = make_inf_signed_dist();
    ch.min_neg_perp = -LARGE_DISTANCE;
    ch.min_pos_perp = LARGE_DISTANCE;
    ch.near_edge_idx = -1;
    ch.near_edge_param = 0.0f;
    return ch;
}

[ForceInline]
public void perp_add_true(inout PerpChannel ch, int edge_idx, SignedDist d, float param) {
    if (sd_less(d, ch.min_true)) {
        ch.min_true = d;
        ch.near_edge_idx = edge_idx;
        ch.near_edge_param = param;
    }
}

[ForceInline]
public void perp_add_perp(inout PerpChannel ch, float d) {
    if (d <= 0.0f && d > ch.min_neg_perp) ch.min_neg_perp = d;
    if (d >= 0.0f && d < ch.min_pos_perp) ch.min_pos_perp = d;
}

[ForceInline]
public void perp_merge(inout PerpChannel dst, PerpChannel src) {
    if (sd_less(src.min_true, dst.min_true)) {
        dst.min_true = src.min_true;
        dst.near_edge_idx = src.near_edge_idx;
        dst.near_edge_param = src.near_edge_param;
    }
    if (src.min_neg_perp > dst.min_neg_perp) dst.min_neg_perp = src.min_neg_perp;
    if (src.min_pos_perp < dst.min_pos_perp) dst.min_pos_perp = src.min_pos_perp;
}

public float perp_compute_distance(PerpChannel ch, float2 p, StructuredBuffer<GpuEdge> edges) {
    float min_dist = ch.min_true.distance < 0.0f ? ch.min_neg_perp : ch.min_pos_perp;
    if (ch.near_edge_idx >= 0) {
        SignedDist d = ch.min_true;
        distance_to_perpendicular_distance(edges[ch.near_edge_idx], d, p, ch.near_edge_param);
        if (abs(d.distance) < abs(min_dist)) {
            min_dist = d.distance;
        }
    }
    return min_dist;
}

[ForceInline]
public bool get_perp_distance(inout float dist, float2 ep, float2 edge_dir) {
    float ts = dot(ep, edge_dir);
    if (ts > 0.0f) {
        float pd = cross2(ep, edge_dir);
        if (abs(pd) < abs(dist)) {
            dist = pd;
            return true;
        }
    }
    return false;
}

public struct MultiSelector {
    public PerpChannel r;
    public PerpChannel g;
    public PerpChannel b;
};

[ForceInline]
public MultiSelector make_multi_selector() {
    MultiSelector s;
    s.r = make_perp_channel();
    s.g = make_perp_channel();
    s.b = make_perp_channel();
    return s;
}

[ForceInline]
public void multi_merge(inout MultiSelector dst, MultiSelector src) {
    perp_merge(dst.r, src.r);
    perp_merge(dst.g, src.g);
    perp_merge(dst.b, src.b);
}

public void multi_add_edge(inout MultiSelector sel, float2 p, int edge_idx, GpuEdge prev_edge, GpuEdge edge, GpuEdge next_edge) {
    float param = 0.0f;
    SignedDist dist = edge_signed_distance(edge, p, param);

    if ((edge.color & EDGE_COLOR_RED) != 0u) perp_add_true(sel.r, edge_idx, dist, param);
    if ((edge.color & EDGE_COLOR_GREEN) != 0u) perp_add_true(sel.g, edge_idx, dist, param);
    if ((edge.color & EDGE_COLOR_BLUE) != 0u) perp_add_true(sel.b, edge_idx, dist, param);

    float2 ap = p - edge_point_start(edge);
    float2 bp = p - edge_point_end(edge);
    float2 a_dir = safe_normalize(edge_direction_start(edge), true);
    float2 b_dir = safe_normalize(edge_direction_end(edge), true);
    float2 prev_dir = safe_normalize(edge_direction_end(prev_edge), true);
    float2 next_dir = safe_normalize(edge_direction_start(next_edge), true);

    float add_val = dot(ap, safe_normalize(prev_dir + a_dir, true));
    float bdd_val = -dot(bp, safe_normalize(b_dir + next_dir, true));
    if (add_val > 0.0f) {
        float pd = dist.distance;
        if (get_perp_distance(pd, ap, -a_dir)) {
            pd = -pd;
            if ((edge.color & EDGE_COLOR_RED) != 0u) perp_add_perp(sel.r, pd);
            if ((edge.color & EDGE_COLOR_GREEN) != 0u) perp_add_perp(sel.g, pd);
            if ((edge.color & EDGE_COLOR_BLUE) != 0u) perp_add_perp(sel.b, pd);
        }
    }
    if (bdd_val > 0.0f) {
        float pd = dist.distance;
        if (get_perp_distance(pd, bp, b_dir)) {
            if ((edge.color & EDGE_COLOR_RED) != 0u) perp_add_perp(sel.r, pd);
            if ((edge.color & EDGE_COLOR_GREEN) != 0u) perp_add_perp(sel.g, pd);
            if ((edge.color & EDGE_COLOR_BLUE) != 0u) perp_add_perp(sel.b, pd);
        }
    }
}

public float4 multi_resolve(MultiSelector sel, float2 p, StructuredBuffer<GpuEdge> edges) {
    float r = perp_compute_distance(sel.r, p, edges);
    float g = perp_compute_distance(sel.g, p, edges);
    float b = perp_compute_distance(sel.b, p, edges);
    SignedDist td = sel.r.min_true;
    if (sd_less(sel.g.min_true, td)) td = sel.g.min_true;
    if (sd_less(sel.b.min_true, td)) td = sel.b.min_true;
    return float4(r, g, b, td.distance);
}

public void perp_add_edge(inout PerpChannel ch, float2 p, int edge_idx, GpuEdge prev_edge, GpuEdge edge, GpuEdge next_edge) {
    float param = 0.0f;
    SignedDist dist = edge_signed_distance(edge, p, param);
    perp_add_true(ch, edge_idx, dist, param);

    float2 ap = p - edge_point_start(edge);
    float2 bp = p - edge_point_end(edge);
    float2 a_dir = safe_normalize(edge_direction_start(edge), true);
    float2 b_dir = safe_normalize(edge_direction_end(edge), true);
    float2 prev_dir = safe_normalize(edge_direction_end(prev_edge), true);
    float2 next_dir = safe_normalize(edge_direction_start(next_edge), true);

    float add_val = dot(ap, safe_normalize(prev_dir + a_dir, true));
    float bdd_val = -dot(bp, safe_normalize(b_dir + next_dir, true));
    if (add_val > 0.0f) {
        float pd = dist.distance;
        if (get_perp_distance(pd, ap, -a_dir)) {
            perp_add_perp(ch, -pd);
        }
    }
    if (bdd_val > 0.0f) {
        float pd = dist.distance;
        if (get_perp_distance(pd, bp, b_dir)) {
            perp_add_perp(ch, pd);
        }
    }
}

public MultiSelector eval_contour_multi(GpuContour c, float2 p, StructuredBuffer<GpuEdge> edges) {
    MultiSelector sel = make_multi_selector();
    if (c.edge_count == 0u) return sel;
    uint base = c.edge_offset;
    uint n = c.edge_count;
    for (uint i = 0u; i < n; ++i) {
        uint prev_i = base + ((i + n - 1u) % n);
        uint cur_i = base + i;
        uint next_i = base + ((i + 1u) % n);
        multi_add_edge(sel, p, int(cur_i), edges[prev_i], edges[cur_i], edges[next_i]);
    }
    return sel;
}

public PerpChannel eval_contour_perp(GpuContour c, float2 p, StructuredBuffer<GpuEdge> edges) {
    PerpChannel ch = make_perp_channel();
    if (c.edge_count == 0u) return ch;
    uint base = c.edge_offset;
    uint n = c.edge_count;
    for (uint i = 0u; i < n; ++i) {
        uint prev_i = base + ((i + n - 1u) % n);
        uint cur_i = base + i;
        uint next_i = base + ((i + 1u) % n);
        perp_add_edge(ch, p, int(cur_i), edges[prev_i], edges[cur_i], edges[next_i]);
    }
    return ch;
}

public SignedDist eval_contour_true(GpuContour c, float2 p, StructuredBuffer<GpuEdge> edges) {
    SignedDist min_d = make_inf_signed_dist();
    for (uint i = 0u; i < c.edge_count; ++i) {
        float dummy = 0.0f;
        SignedDist d = edge_signed_distance(edges[c.edge_offset + i], p, dummy);
        if (sd_less(d, min_d)) min_d = d;
    }
    return min_d;
}

public float evaluate_psdf(GpuJob job, float2 p, StructuredBuffer<GpuContour> contours, StructuredBuffer<GpuEdge> edges) {
    if (!job_overlap_support(job) || job.contour_count <= 1u) {
        PerpChannel ch = make_perp_channel();
        for (uint ci = 0u; ci < job.contour_count; ++ci) {
            perp_merge(ch, eval_contour_perp(contours[job.contour_offset + ci], p, edges));
        }
        return perp_compute_distance(ch, p, edges);
    }

    PerpChannel shape_sel = make_perp_channel();
    PerpChannel inner_sel = make_perp_channel();
    PerpChannel outer_sel = make_perp_channel();

    for (uint ci = 0u; ci < job.contour_count; ++ci) {
        GpuContour c = contours[job.contour_offset + ci];
        PerpChannel c_sel = eval_contour_perp(c, p, edges);
        float c_dist = perp_compute_distance(c_sel, p, edges);
        perp_merge(shape_sel, c_sel);
        if (c.winding > 0 && c_dist >= 0.0f) perp_merge(inner_sel, c_sel);
        if (c.winding < 0 && c_dist <= 0.0f) perp_merge(outer_sel, c_sel);
    }

    float shape_dist = perp_compute_distance(shape_sel, p, edges);
    float inner_dist = perp_compute_distance(inner_sel, p, edges);
    float outer_dist = perp_compute_distance(outer_sel, p, edges);
    float dist = -LARGE_DISTANCE;
    int winding = 0;

    if (inner_dist >= 0.0f && abs(inner_dist) <= abs(outer_dist)) {
        dist = inner_dist;
        winding = 1;
    } else if (outer_dist <= 0.0f && abs(outer_dist) < abs(inner_dist)) {
        dist = outer_dist;
        winding = -1;
    } else {
        return shape_dist;
    }

    // Two-pass refinement without large register array
    for (uint ci = 0u; ci < job.contour_count; ++ci) {
        GpuContour c = contours[job.contour_offset + ci];
        if ((winding > 0 && c.winding > 0) || (winding < 0 && c.winding < 0)) {
            float cd = perp_compute_distance(eval_contour_perp(c, p, edges), p, edges);
            if (winding > 0) {
                if (abs(cd) < abs(outer_dist) && cd > dist) dist = cd;
            } else {
                if (abs(cd) < abs(inner_dist) && cd < dist) dist = cd;
            }
        }
    }
    for (uint ci = 0u; ci < job.contour_count; ++ci) {
        GpuContour c = contours[job.contour_offset + ci];
        if (c.winding != winding) {
            float cd = perp_compute_distance(eval_contour_perp(c, p, edges), p, edges);
            if (cd * dist >= 0.0f && abs(cd) < abs(dist)) dist = cd;
        }
    }
    if (dist == shape_dist) return shape_dist;
    return dist;
}

public float evaluate_sdf(GpuJob job, float2 p, StructuredBuffer<GpuContour> contours, StructuredBuffer<GpuEdge> edges) {
    if (!job_overlap_support(job) || job.contour_count <= 1u) {
        SignedDist min_d = make_inf_signed_dist();
        for (uint ci = 0u; ci < job.contour_count; ++ci) {
            SignedDist cd = eval_contour_true(contours[job.contour_offset + ci], p, edges);
            if (sd_less(cd, min_d)) min_d = cd;
        }
        return min_d.distance;
    }

    SignedDist shape_d = make_inf_signed_dist();
    SignedDist inner_d = make_inf_signed_dist();
    SignedDist outer_d = make_inf_signed_dist();

    for (uint ci = 0u; ci < job.contour_count; ++ci) {
        GpuContour c = contours[job.contour_offset + ci];
        SignedDist cd = eval_contour_true(c, p, edges);
        if (sd_less(cd, shape_d)) shape_d = cd;
        if (c.winding > 0 && cd.distance >= 0.0f && sd_less(cd, inner_d)) inner_d = cd;
        if (c.winding < 0 && cd.distance <= 0.0f && sd_less(cd, outer_d)) outer_d = cd;
    }

    float inner_s = inner_d.distance;
    float outer_s = outer_d.distance;
    float dist = -LARGE_DISTANCE;
    int winding = 0;

    if (inner_s >= 0.0f && abs(inner_s) <= abs(outer_s)) {
        dist = inner_s;
        winding = 1;
    } else if (outer_s <= 0.0f && abs(outer_s) < abs(inner_s)) {
        dist = outer_s;
        winding = -1;
    } else {
        return shape_d.distance;
    }

    for (uint ci = 0u; ci < job.contour_count; ++ci) {
        GpuContour c = contours[job.contour_offset + ci];
        if ((winding > 0 && c.winding > 0) || (winding < 0 && c.winding < 0)) {
            float cd = eval_contour_true(c, p, edges).distance;
            if (winding > 0) {
                if (abs(cd) < abs(outer_s) && cd > dist) dist = cd;
            } else {
                if (abs(cd) < abs(inner_s) && cd < dist) dist = cd;
            }
        }
    }
    for (uint ci = 0u; ci < job.contour_count; ++ci) {
        GpuContour c = contours[job.contour_offset + ci];
        if (c.winding != winding) {
            float cd = eval_contour_true(c, p, edges).distance;
            if (cd * dist >= 0.0f && abs(cd) < abs(dist)) dist = cd;
        }
    }
    return dist;
}

public float4 evaluate_msdf_or_mtsdf(GpuJob job, float2 p, StructuredBuffer<GpuContour> contours, StructuredBuffer<GpuEdge> edges) {
    if (!job_overlap_support(job) || job.contour_count <= 1u) {
        MultiSelector sel = make_multi_selector();
        for (uint ci = 0u; ci < job.contour_count; ++ci) {
            multi_merge(sel, eval_contour_multi(contours[job.contour_offset + ci], p, edges));
        }
        return multi_resolve(sel, p, edges);
    }

    MultiSelector shape_sel = make_multi_selector();
    MultiSelector inner_sel = make_multi_selector();
    MultiSelector outer_sel = make_multi_selector();

    for (uint ci = 0u; ci < job.contour_count; ++ci) {
        GpuContour c = contours[job.contour_offset + ci];
        MultiSelector c_sel = eval_contour_multi(c, p, edges);
        float4 cd = multi_resolve(c_sel, p, edges);
        multi_merge(shape_sel, c_sel);
        float med = median3(cd.rgb);
        if (c.winding > 0 && med >= 0.0f) multi_merge(inner_sel, c_sel);
        if (c.winding < 0 && med <= 0.0f) multi_merge(outer_sel, c_sel);
    }

    float4 shape_d = multi_resolve(shape_sel, p, edges);
    float4 inner_d = multi_resolve(inner_sel, p, edges);
    float4 outer_d = multi_resolve(outer_sel, p, edges);
    float inner_s = median3(inner_d.rgb);
    float outer_s = median3(outer_d.rgb);
    float4 dist = float4(-LARGE_DISTANCE, -LARGE_DISTANCE, -LARGE_DISTANCE, -LARGE_DISTANCE);
    int winding = 0;

    if (inner_s >= 0.0f && abs(inner_s) <= abs(outer_s)) {
        dist = inner_d;
        winding = 1;
    } else if (outer_s <= 0.0f && abs(outer_s) < abs(inner_s)) {
        dist = outer_d;
        winding = -1;
    } else {
        return shape_d;
    }

    for (uint ci = 0u; ci < job.contour_count; ++ci) {
        GpuContour c = contours[job.contour_offset + ci];
        if ((winding > 0 && c.winding > 0) || (winding < 0 && c.winding < 0)) {
            float4 cd = multi_resolve(eval_contour_multi(c, p, edges), p, edges);
            float cm = median3(cd.rgb);
            if (winding > 0) {
                if (abs(cm) < abs(outer_s) && cm > median3(dist.rgb)) dist = cd;
            } else {
                if (abs(cm) < abs(inner_s) && cm < median3(dist.rgb)) dist = cd;
            }
        }
    }
    for (uint ci = 0u; ci < job.contour_count; ++ci) {
        GpuContour c = contours[job.contour_offset + ci];
        if (c.winding != winding) {
            float4 cd = multi_resolve(eval_contour_multi(c, p, edges), p, edges);
            float cm = median3(cd.rgb);
            float dm = median3(dist.rgb);
            if (cm * dm >= 0.0f && abs(cm) < abs(dm)) dist = cd;
        }
    }
    if (median3(dist.rgb) == median3(shape_d.rgb)) return shape_d;
    return dist;
}
