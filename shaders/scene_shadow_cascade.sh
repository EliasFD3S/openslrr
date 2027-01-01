// Cascade atlas sampling (#371), included twice by scene_shadow.sh: for the
// current atlas, and for the atlas of the previous sun direction while the
// shadows crossfade after a sun step. The includer defines SHADOW_ATLAS,
// SHADOW_CASCADES, the three function names and SHADOW_COVERAGE (1: return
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
float SHADOW_CASCADE_VISIBILITY(vec3 world, vec3 normal, float distanceToEye)
{
    // Evaluate coordinates outside distance branches to keep their derivatives coherent.
    vec4 w=vec4(world-u_shadowOrigin.xyz,1.0);
    vec3 p0=mul(SHADOW_CASCADES[0],w).xyz;
    vec3 p1=mul(SHADOW_CASCADES[1],w).xyz;
    vec3 p2=mul(SHADOW_CASCADES[2],w).xyz;
    vec3 p3=mul(SHADOW_CASCADES[3],w).xyz;
    // Normal offset: a receiver at a grazing angle to the sun spans several
    // light-depth units within one texel, more than the 2 cm bias and the
    // screen-space receiver gradient can cover. That gradient is wrong where a
    // pixel quad straddles two triangles, which drew acne lines along terrain
    // edges in the coarse cascades and dashes on walls and car sides seen
    // edge-on by the sun. Sample each cascade one of its texels off the
    // surface, scaled by the sine of the sun angle (none facing the sun).
    // The gradients above stay on the surface itself.
    vec3 depthAxis=vec3(mul(SHADOW_CASCADES[0],vec4(1.0,0.0,0.0,0.0)).z,
                        mul(SHADOW_CASCADES[0],vec4(0.0,1.0,0.0,0.0)).z,
                        mul(SHADOW_CASCADES[0],vec4(0.0,0.0,1.0,0.0)).z);
    float facing=abs(dot(normal,depthAxis*inversesqrt(max(dot(depthAxis,depthAxis),1e-20))));
    float grazing=sqrt(saturate(1.0-facing*facing));
    // Tile texel in world units: tile width 2*extent over 0.5/atlasTexel texels.
    vec4 offset=u_shadowRanges*1.1*(4.0*u_staticShadowParams.y*SHADOW_NORMAL_OFFSET*grazing);
    vec3 q0=mul(SHADOW_CASCADES[0],vec4(w.xyz+normal*offset.x,1.0)).xyz;
    vec3 q1=mul(SHADOW_CASCADES[1],vec4(w.xyz+normal*offset.y,1.0)).xyz;
    vec3 q2=mul(SHADOW_CASCADES[2],vec4(w.xyz+normal*offset.z,1.0)).xyz;
    vec3 q3=mul(SHADOW_CASCADES[3],vec4(w.xyz+normal*offset.w,1.0)).xyz;
    // Bias represents 2 cm along the light depth, independent of cascade size.
    vec4 bias=vec4(.02,.02,.02,.02)/(2.0*(u_shadowRanges*1.1+vec4(768.0,768.0,768.0,768.0)));
    // Evaluate derivatives before radial selection and correct each texel's
    // reference depth on the receiver plane, including the widest footprint.
    vec2 g0=shadowReceiverGradient(p0),g1=shadowReceiverGradient(p1);
    vec2 g2=shadowReceiverGradient(p2),g3=shadowReceiverGradient(p3);
    // A pixel quad that straddles two surfaces (pole on ground, kerb, wall/
    // floor crease) yields an arbitrary slope; applied across the 4x4
    // footprint it compares taps against far-off depths. Bound it to a real
    // receiver slope of 20:1 (about 87 degrees from the light), converted to
    // this cascade's depth/width units: width 2*extent, depth 2*(extent+768).
    vec4 extent=u_shadowRanges*1.1;
    vec4 slopeLimit=vec4(20.0,20.0,20.0,20.0)*extent/(extent+vec4(768.0,768.0,768.0,768.0));
    g0=clampReceiverGradient(g0,slopeLimit.x);g1=clampReceiverGradient(g1,slopeLimit.y);
    g2=clampReceiverGradient(g2,slopeLimit.z);g3=clampReceiverGradient(g3,slopeLimit.w);
    // Select only the current and adjacent level; do not sample every tile.
    float s1=step(u_shadowRanges.x,distanceToEye);
    float s2=step(u_shadowRanges.y,distanceToEye);
    float s3=step(u_shadowRanges.z,distanceToEye);
    vec3 primary=mix(q0,q1,s1);
    primary=mix(primary,q2,s2);primary=mix(primary,q3,s3);
    vec3 adjacent=mix(q1,q2,s1);adjacent=mix(adjacent,q3,s2);
    vec2 tile=mix(vec2(0.0,0.0),vec2(.5,0.0),s1);
    tile=mix(tile,vec2(0.0,.5),s2);tile=mix(tile,vec2(.5,.5),s3);
    vec2 nextTile=mix(vec2(.5,0.0),vec2(0.0,.5),s1);
    nextTile=mix(nextTile,vec2(.5,.5),s2);
#if SHADOW_COVERAGE
    {
        float primaryEdge=min(min(primary.x,1.0-primary.x),min(primary.y,1.0-primary.y));
        if(primaryEdge<=u_staticShadowParams.y*4.0 || primary.z<=0.0 || primary.z>=1.0) return -1.0;
    }
#endif
    float primaryBias=mix(bias.x,bias.y,s1);
    primaryBias=mix(primaryBias,bias.z,s2);primaryBias=mix(primaryBias,bias.w,s3);
    float nextBias=mix(bias.y,bias.z,s1);nextBias=mix(nextBias,bias.w,s2);
    float radius=mix(u_shadowRanges.x,u_shadowRanges.y,s1);
    radius=mix(radius,u_shadowRanges.z,s2);
    float blend=smoothstep(radius*.85,radius,distanceToEye)*(1.0-s3);
    vec2 gradient=mix(g0,g1,s1);gradient=mix(gradient,g2,s2);gradient=mix(gradient,g3,s3);
    vec2 nextGradient=mix(g1,g2,s1);nextGradient=mix(nextGradient,g3,s2);
    float a=SHADOW_TAP_FIELD(primary,tile,.5,primaryBias,gradient);
    float result=a;
    if(blend>0.0) result=mix(a,SHADOW_TAP_FIELD(adjacent,nextTile,.5,nextBias,nextGradient),blend);
    return mix(result,1.0,smoothstep(u_shadowRanges.w*.9,u_shadowRanges.w,distanceToEye));
}
