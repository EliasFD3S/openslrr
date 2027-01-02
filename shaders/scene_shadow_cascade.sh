// Cascade atlas sampling (#371), included twice by scene_shadow.sh: for the
// current atlas, and for the atlas of the previous sun direction while the
// shadows crossfade after a sun step. The includer defines SHADOW_ATLAS,
// SHADOW_CASCADES, the four function names and SHADOW_COVERAGE (1: return
// -1 where the atlas does not cover the receiver).
float SHADOW_FIELD_TAP(vec2 uv,vec3 p,vec2 receiverUv,vec2 gradient,float scale,float bias) {
    float depth=p.z+dot(gradient,(uv-receiverUv)/scale)-bias;
    return shadow2D(SHADOW_ATLAS,vec3(uv,depth));
}
float SHADOW_TAP_FIELD(vec3 p,vec2 tile,float scale,float bias,vec2 gradient)
{
    float edge=min(min(p.x,1.0-p.x),min(p.y,1.0-p.y));
    float texel=u_staticShadowParams.y/scale;
    if(edge<=texel*2.0 || p.z<=0.0 || p.z>=1.0) return 1.0;
    vec2 atlasTexel=vec2(u_staticShadowParams.y,u_staticShadowParams.y);
    vec2 uv=p.xy*scale+tile;
    vec2 grid=uv/atlasTexel-vec2(0.5,0.5);
    vec2 base=(floor(grid)+vec2(0.5,0.5))*atlasTexel;
    vec2 phase=fract(grid);
    if(u_shadowFilter.x>0.5) {
        // Reuse coordinates and filter weights along each axis. Each tap
        // still has its own receiver-plane depth, including at a tile edge.
        bool wide = u_shadowFilter.x > 1.5;
        vec4 wx = shadowAxisWeights(phase.x, wide);
        vec4 wy = shadowAxisWeights(phase.y, wide);
        vec4 offsets = vec4(-1.0, 0.0, 1.0, 2.0);
        vec2 lo = tile + atlasTexel * 0.5;
        vec2 hi = tile + vec2(scale, scale) - atlasTexel * 0.5;
        vec4 u = clamp(base.x + offsets * atlasTexel.x, lo.x, hi.x);
        vec4 v = clamp(base.y + offsets * atlasTexel.y, lo.y, hi.y);
        float result = 0.0;
        for (int y = 0; y < 4; ++y) {
            for (int x = 0; x < 4; ++x) {
                vec2 q = vec2(u[x], v[y]);
                result += wx[x] * wy[y] * SHADOW_FIELD_TAP(q,p,uv,gradient,scale,bias);
            }
        }
        return result;
    }
    vec2 weight=u_shadowFilter.x<0.5?smoothstep(vec2(0.15,0.15),vec2(0.85,0.85),phase):phase;
    vec2 a=base,b=base+vec2(atlasTexel.x,0.0),c=base+vec2(0.0,atlasTexel.y),d=base+atlasTexel;
    return mix(mix(SHADOW_FIELD_TAP(a,p,uv,gradient,scale,bias),SHADOW_FIELD_TAP(b,p,uv,gradient,scale,bias),weight.x),
               mix(SHADOW_FIELD_TAP(c,p,uv,gradient,scale,bias),SHADOW_FIELD_TAP(d,p,uv,gradient,scale,bias),weight.x),weight.y);
}
// Every cascade is orthographic. Project the already differentiated
// surface with w=0 so neither a varying tile choice nor its normal
// offset enters the slope. The two sun directions use their own axes.
float SHADOW_SAMPLE_LEVEL(int level, vec3 world, vec3 offset, vec3 dx, vec3 dy, bool primary)
{
    mat4 projection = SHADOW_CASCADES[level];
    float extent = 1.1 * u_shadowRanges[level];
    // A full texel on the outer tile can put the sample a metre in
    // front of a thin caster. Keep the near tile's acne protection
    // (#595) and cap the others at 14 cm before the angle factor.
    // The receiver gradient still compensates across the entire kernel.
    float maxExtent = max(1.1 * u_shadowRanges.x, 0.14 / (4.0 * u_staticShadowParams.y));
    vec3 p = mul(projection, vec4(world + offset * min(extent, maxExtent), 1.0)).xyz;
#if SHADOW_COVERAGE
    // Uncovered receivers retain the current sun instead of blending
    // toward white as they move beyond the previous atlas.
    float edge = min(min(p.x,1.0-p.x),min(p.y,1.0-p.y));
    if (primary && (edge <= u_staticShadowParams.y * 4.0 || p.z <= 0.0 || p.z >= 1.0))
        return -1.0;
#endif
    vec2 gradient = receiverGradientFrom(mul(projection, vec4(dx, 0.0)).xyz,
                                         mul(projection, vec4(dy, 0.0)).xyz);
    // Bound slopes at discontinuities to 20:1 in world units. Depth
    // spans 2*(extent+768) metres. Bias is 2 cm along the light axis.
    float invDepth = 1.0 / (extent + 768.0);
    gradient = clampReceiverGradient(gradient, 20.0 * extent * invDepth);
    vec2 tile = vec2(level == 1 || level == 3 ? 0.5 : 0.0, level >= 2 ? 0.5 : 0.0);
    return SHADOW_TAP_FIELD(p, tile, 0.5, 0.01 * invDepth, gradient);
}

float SHADOW_CASCADE_VISIBILITY(vec3 world, vec3 normal, vec3 dx, vec3 dy, float distanceToEye,
                                bool twoSided)
{
    int level = distanceToEye < u_shadowRanges.x ? 0 : distanceToEye < u_shadowRanges.y ? 1 :
                distanceToEye < u_shadowRanges.z ? 2 : 3;
    float radius = u_shadowRanges[level];
    float blend = level < 3 ? smoothstep(radius * 0.85, radius, distanceToEye) : 0.0;
    vec3 depthAxis = vec3(mul(SHADOW_CASCADES[0], vec4(1.0,0.0,0.0,0.0)).z,
                          mul(SHADOW_CASCADES[0], vec4(0.0,1.0,0.0,0.0)).z,
                          mul(SHADOW_CASCADES[0], vec4(0.0,0.0,1.0,0.0)).z);
    float facing = dot(normal, depthAxis * inversesqrt(max(dot(depthAxis, depthAxis), 1e-20)));
    // Each atlas has its own light direction during a sun step. A
    // backlit card receives on its far side. Offset it toward this
    // atlas's light, keeping solid walls on the visible side.
    if (twoSided && facing > 0.0) normal = -normal;
    float grazing = sqrt(saturate(1.0 - facing * facing));
    // Up to one texel at grazing incidence. A tile spans half the atlas.
    vec3 offset = normal * (4.0 * u_staticShadowParams.y * SHADOW_NORMAL_OFFSET * grazing);
    float result = SHADOW_SAMPLE_LEVEL(level, world, offset, dx, dy, true);
    if (blend > 0.0 && level < 3 && result >= 0.0)
        result = mix(result, SHADOW_SAMPLE_LEVEL(level + 1, world, offset, dx, dy, false), blend);
    return result;
}
