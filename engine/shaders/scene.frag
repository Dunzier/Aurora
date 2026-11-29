#version 450

struct Light {
    vec4 direction;
    vec4 color;
};

// Shared by scene.vert, scene.frag, and shadow.vert; change all three together.
layout(set = 0, binding = 0) uniform FrameUniforms {
    mat4 view;
    mat4 projection;
    vec4 camera_position;
    vec4 light_count;
    Light lights[8];
    mat4 cascade_view_projection[4];
    vec4 cascade_splits;
    vec4 cascade_texel_size;
    vec4 shadow_params;  // x = enabled, y = caster light index, z = 1 / map size
    // x = environment enabled, y = intensity, z = rotation, w = max
    // Prefiltered environment map LOD.
    vec4 environment_params;
} frame;

layout(set = 0, binding = 1) uniform sampler2DArrayShadow shadow_map;

layout(set = 1, binding = 0) uniform MaterialUniforms {
    vec4 base_color_factor;
    vec4 emissive_factor;
    float metallic_factor;
    float roughness_factor;
    float normal_scale;
    float occlusion_strength;
    float alpha_cutoff;
    uint flags;
} material;

layout(set = 1, binding = 1) uniform sampler2D base_color_texture;
layout(set = 1, binding = 2) uniform sampler2D metallic_roughness_texture;
layout(set = 1, binding = 3) uniform sampler2D normal_texture;
layout(set = 1, binding = 4) uniform sampler2D occlusion_texture;
layout(set = 1, binding = 5) uniform sampler2D emissive_texture;

layout(set = 2, binding = 0) uniform samplerCube irradiance_map;
layout(set = 2, binding = 1) uniform samplerCube prefiltered_map;
layout(set = 2, binding = 2) uniform sampler2D brdf_lut;

layout(location = 0) in vec3 v_world_position;
layout(location = 1) in vec3 v_normal;
layout(location = 2) in vec4 v_tangent;
layout(location = 3) in vec2 v_uv0;
layout(location = 4) in vec2 v_uv1;
layout(location = 5) in vec4 v_color;

layout(location = 0) out vec4 out_color;

const float kPi = 3.14159265359;

const uint kMaskAlpha = 1u;
const uint kBaseUv1 = 2u;
const uint kMetallicRoughnessUv1 = 4u;
const uint kNormalUv1 = 8u;
const uint kOcclusionUv1 = 16u;
const uint kEmissiveUv1 = 32u;

vec2 uv_for(uint bit) {
    return ((material.flags & bit) != 0u) ? v_uv1 : v_uv0;
}

void main() {
    vec4 base = texture(base_color_texture, uv_for(kBaseUv1));
    vec4 color = material.base_color_factor * base * v_color;
    if ((material.flags & kMaskAlpha) != 0u && color.a < material.alpha_cutoff) {
        discard;
    }

    vec4 metallic_roughness = texture(metallic_roughness_texture, uv_for(kMetallicRoughnessUv1));
    float metallic = clamp(material.metallic_factor * metallic_roughness.b, 0.0, 1.0);
    float roughness = clamp(material.roughness_factor * metallic_roughness.g, 0.04, 1.0);

    vec3 V = normalize(frame.camera_position.xyz - v_world_position);
    bool has_normal = dot(v_normal, v_normal) > 1e-8;
    vec3 base_normal;
    if (has_normal) {
        base_normal = normalize(v_normal);
    } else {
        // The screen-space winding is flipped by the negative viewport, so
        // orient the derivative normal toward the viewer.
        base_normal = cross(dFdx(v_world_position), dFdy(v_world_position));
        if (dot(base_normal, base_normal) < 1e-12) {
            base_normal = vec3(0.0, 0.0, 1.0);
        }
        base_normal = normalize(base_normal);
        if (dot(base_normal, V) < 0.0) {
            base_normal = -base_normal;
        }
    }

    vec2 normal_uv = uv_for(kNormalUv1);
    vec3 T;
    float handedness = 1.0;
    if (v_tangent.w != 0.0) {
        T = normalize(v_tangent.xyz);
        handedness = v_tangent.w;
    } else {
        vec3 dp1 = dFdx(v_world_position);
        vec3 dp2 = dFdy(v_world_position);
        vec2 duv1 = dFdx(normal_uv);
        vec2 duv2 = dFdy(normal_uv);
        T = cross(dp2, base_normal) * duv1.x + cross(base_normal, dp1) * duv2.x;
        if (dot(T, T) < 1e-12) {
            vec3 axis = abs(base_normal.y) < 0.99 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
            T = cross(axis, base_normal);
        }
        T = normalize(T);
    }
    T = normalize(T - base_normal * dot(base_normal, T));
    vec3 B = cross(base_normal, T) * handedness;
    vec3 tangent_normal = texture(normal_texture, normal_uv).xyz * 2.0 - 1.0;
    tangent_normal.xy *= material.normal_scale;
    vec3 N = normalize(T * tangent_normal.x + B * tangent_normal.y +
                       base_normal * tangent_normal.z);
    if (has_normal && !gl_FrontFacing) {
        N = -N;
    }

    vec3 emissive =
        material.emissive_factor.rgb * texture(emissive_texture, uv_for(kEmissiveUv1)).rgb;
    vec3 base_color = color.rgb;
    vec3 F0 = mix(vec3(0.04), base_color, metallic);

    float shadow = 1.0;
    if (frame.shadow_params.x != 0.0) {
        float view_depth = -(frame.view * vec4(v_world_position, 1.0)).z;
        int cascade = -1;
        if (view_depth <= frame.cascade_splits.x) {
            cascade = 0;
        } else if (view_depth <= frame.cascade_splits.y) {
            cascade = 1;
        } else if (view_depth <= frame.cascade_splits.z) {
            cascade = 2;
        } else if (view_depth <= frame.cascade_splits.w) {
            cascade = 3;
        }
        if (cascade >= 0) {
            vec4 light_clip = frame.cascade_view_projection[cascade] * vec4(v_world_position, 1.0);
            vec3 projected = light_clip.xyz / light_clip.w;
            // The shadow pass uses the same negative viewport as the scene,
            // so the stored map is flipped in Y.
            vec2 uv = vec2(projected.x * 0.5 + 0.5, 0.5 - projected.y * 0.5);
            if (projected.z >= 0.0 && projected.z <= 1.0 && uv.x >= 0.0 && uv.x <= 1.0 &&
                uv.y >= 0.0 && uv.y <= 1.0) {
                vec2 texel = vec2(frame.shadow_params.z);
                float sum = 0.0;
                for (int y = -1; y <= 1; ++y) {
                    for (int x = -1; x <= 1; ++x) {
                        sum += texture(shadow_map, vec4(uv + vec2(x, y) * texel, float(cascade),
                                                        projected.z));
                    }
                }
                shadow = sum / 9.0;
            }
        }
    }

    vec3 result = emissive;
    uint light_total = uint(frame.light_count.x);
    for (uint index = 0u; index < light_total; ++index) {
        vec3 L = normalize(-frame.lights[index].direction.xyz);
        float NdotL = max(dot(N, L), 0.0);
        if (NdotL <= 0.0) {
            continue;
        }
        vec3 H = normalize(V + L);
        float NdotV = max(dot(N, V), 1e-4);
        float NdotH = max(dot(N, H), 0.0);
        float VdotH = max(dot(V, H), 0.0);

        float alpha = roughness * roughness;
        float alpha_squared = alpha * alpha;
        float denominator = NdotH * NdotH * (alpha_squared - 1.0) + 1.0;
        float distribution = alpha_squared / (kPi * denominator * denominator);
        float lambda_v = NdotL * sqrt(NdotV * NdotV * (1.0 - alpha_squared) + alpha_squared);
        float lambda_l = NdotV * sqrt(NdotL * NdotL * (1.0 - alpha_squared) + alpha_squared);
        float visibility = 0.5 / (lambda_v + lambda_l);
        vec3 fresnel = F0 + (vec3(1.0) - F0) * pow(1.0 - VdotH, 5.0);

        vec3 diffuse = (vec3(1.0) - fresnel) * (1.0 - metallic) * base_color / kPi;
        vec3 specular = fresnel * visibility * distribution;
        vec3 radiance = (diffuse + specular) * frame.lights[index].color.rgb * NdotL;
        if (frame.shadow_params.x != 0.0 && int(index) == int(frame.shadow_params.y)) {
            radiance *= shadow;
        }
        result += radiance;
    }

    // The imported occlusion channel scales only the indirect terms. glTF
    // blends the sampled value with the material strength.
    float occlusion = texture(occlusion_texture, uv_for(kOcclusionUv1)).r;
    occlusion = clamp(1.0 + material.occlusion_strength * (occlusion - 1.0), 0.0, 1.0);

    if (frame.environment_params.x != 0.0) {
        float cosine = cos(frame.environment_params.z);
        float sine = sin(frame.environment_params.z);
        mat3 rotation = mat3(vec3(cosine, 0.0, -sine), vec3(0.0, 1.0, 0.0),
                             vec3(sine, 0.0, cosine));
        vec3 irradiance = textureLod(irradiance_map, rotation * N, 0.0).rgb;
        vec3 reflection = reflect(-V, N);
        vec3 prefiltered = textureLod(prefiltered_map, rotation * reflection,
                                      roughness * frame.environment_params.w).rgb;
        vec2 brdf = textureLod(brdf_lut, vec2(max(dot(N, V), 0.0), roughness), 0.0).rg;

        vec3 indirect_diffuse = irradiance * base_color * (1.0 - metallic) * occlusion;
        vec3 indirect_specular = prefiltered * (F0 * brdf.x + brdf.y) * occlusion;
        result += frame.environment_params.y * (indirect_diffuse + indirect_specular);
    }
    out_color = vec4(result, 1.0);
}
