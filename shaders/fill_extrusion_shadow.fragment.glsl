precision highp float;

in highp vec4 v_color;
in highp vec4 v_shadow_pos[4];
in highp float v_slope;
in highp float v_wallness;
flat in int v_cascade_count;

layout (std140) uniform FillExtrusionShadowPropsUBO {
    highp vec4 u_color;
    highp vec4 u_light_color_pad;
    highp vec4 u_light_position_base;
    highp float u_height;
    highp float u_light_intensity;
    highp float u_vertical_gradient;
    highp float u_opacity;
    highp float u_shadow_intensity;
    highp float u_shadow_texel_size;
    highp float u_shadow_bias;
    highp float u_shadow_slope_bias;
};

uniform highp sampler2D u_shadowmap0;
uniform highp sampler2D u_shadowmap1;
uniform highp sampler2D u_shadowmap2;
uniform highp sampler2D u_shadowmap3;

float fe_unpackShadowDepth(vec4 rgba) {
    float d = dot(rgba, vec4(1.0, 1.0/255.0, 1.0/65025.0, 1.0/16581375.0));
    // Unwritten shadow-map texels read all-zero == packed depth 0.0 (the light's near plane). The map
    // is seeded + cleared to white (far, 1.0) so "no caster" reads lit, but a texel the caster pass
    // never populated for the sampled image can still read 0.0 on some backends (observed on
    // Vulkan/Mali: the receiver samples an image whose far-field/edge texels were never covered by the
    // white seed or clear the render/readback sees), and 0.0 compares NEARER than every roof -> the
    // entire far field is wrongly shadowed (the grey-roof "D3" artifact). ShadowFrustum::fit pads the
    // ortho near plane BELOW the tallest caster (zPad), so no real occluder ever encodes depth ~0;
    // treat a ~0 texel as FAR so an unwritten sample never occludes. Behaviour-identical for every real
    // caster (ndc.z >= ~0.02) and the white far seed (1.0); only the all-zero sentinel is remapped.
    return d < (0.5 / 255.0) ? 1.0 : d;
}

// The shadow filter: the mean of four bilinear taps half a texel around `uv`. Together the taps cover 3x3 texels,
// so it reads 9 of them once with the summed weights instead of 16. The map stores RGBA8-PACKED depth, so each
// texel is compared FIRST and weighted after that.
float fe_pcf(highp sampler2D tex, highp vec2 uv, float texel, float current) {
    highp vec2 t = uv / texel;
    highp vec2 base = floor(t);
    highp vec2 f = t - base;
    highp vec3 wx = vec3(1.0 - f.x, 1.0, f.x);
    highp vec3 wy = vec3(1.0 - f.y, 1.0, f.y);
    float l = 0.0;
    for (int y = 0; y < 3; ++y) {
        for (int x = 0; x < 3; ++x) {
            highp vec2 texelCenter = (base + vec2(float(x), float(y)) - 0.5) * texel;
            float d = fe_unpackShadowDepth(textureLod(tex, texelCenter, 0.0));
            l += wx[x] * wy[y] * (current <= d ? 1.0 : 0.0);
        }
    }
    return l / 4.0;
}

// Returns lit in [0,1] when this cascade contains the fragment, or -1.0 when it doesn't (so the
// caller falls through to the next, wider cascade).
float fe_cascade(highp sampler2D tex, highp vec4 sp, int cIdx) {
    highp vec3 ndc = sp.xyz / sp.w;
    highp vec2 uv = ndc.xy * 0.5 + 0.5; // GL bottom-left origin: no uv.y flip (unlike Metal)
    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0 || ndc.z < 0.0 || ndc.z > 1.0) {
        return -1.0;
    }
    // UNIFORM bias scale across cascades. The near cascade's tighter frustum means MORE depth
    // precision per texel, not less, so it must never carry more bias than the far cascade — a
    // larger near-cascade scale delays roof-received shadow onset exactly where precision is
    // highest. Building receiver only; walls are separately suppressed, so bias here can't leak
    // onto walls.
    float biasScale = 4.0;
    float current = ndc.z - (u_shadow_bias + v_slope * u_shadow_slope_bias) * biasScale;
    return fe_pcf(tex, uv, u_shadow_texel_size, current);
}

void main() {
    highp vec4 color = v_color;

    // CASCADED SHADOW MAPS: tightest containing cascade wins (hard transition). ES 3.0 cannot index a
    // sampler array by a loop variable, so the near->far walk is an explicit static-sampler if-chain.
    float lit = 1.0;
    float r = -1.0;
    if (v_cascade_count > 0) {
        r = fe_cascade(u_shadowmap0, v_shadow_pos[0], 0);
        if (r >= 0.0) {
            lit = r;
        } else if (v_cascade_count > 1) {
            r = fe_cascade(u_shadowmap1, v_shadow_pos[1], 1);
            if (r >= 0.0) {
                lit = r;
            } else if (v_cascade_count > 2) {
                r = fe_cascade(u_shadowmap2, v_shadow_pos[2], 2);
                if (r >= 0.0) {
                    lit = r;
                } else if (v_cascade_count > 3) {
                    r = fe_cascade(u_shadowmap3, v_shadow_pos[3], 3);
                    if (r >= 0.0) {
                        lit = r;
                    }
                }
            }
        }
    }

    // Suppress the (projective-aliased) cast shadow on near-vertical walls; keep it on roofs.
    lit = mix(lit, 1.0, smoothstep(0.4, 0.85, v_wallness));
    color.rgb *= (1.0 - (1.0 - lit) * u_shadow_intensity);
    fragColor = color;

#ifdef OVERDRAW_INSPECTOR
    fragColor = vec4(1.0);
#endif
}
