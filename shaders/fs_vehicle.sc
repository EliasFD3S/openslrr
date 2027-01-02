$input v_normal, v_texcoord0, v_texcoord1, v_texcoord2, v_viewPos, v_worldPos, v_staticShadow, v_tint
#include <bgfx_shader.sh>
SAMPLER2D(s_texColor, 0);
SAMPLER2D(s_vehicleMix, 1);
SAMPLER2D(s_vehicleEnv, 2);
SAMPLERCUBE(s_sceneReflection, 4);
SAMPLER2DSHADOW(s_staticShadow, 5);
SAMPLER2DSHADOW(s_interiorSun, 6);
SAMPLER2DSHADOW(s_fixtureShadow, 7);
SAMPLER2D(s_sunAperture, 8);
SAMPLER2D(s_glassCrack, 15);
#define VEHICLE_CLOUDS 1
#include "scene_shadow.sh"
#include "ambient_occlusion.sh"
#include "fog.sh"
#include "fog_shafts.sh"
// x: reflection mode, y: two-sided material, z: what an instance's paint
// (v_tint) does to the diffuse: 1 multiplies it, 2 replaces it.
// w enables the exterior coating. 2 marks opaque textured panels.
uniform vec4 u_dynamicReflection;
uniform vec4 u_reflectionProbe;
uniform vec4 u_reflectionBoxMin;
uniform vec4 u_reflectionBoxMax;
uniform vec4 u_lightmap;
uniform vec4 u_vehicleLayers; // mix enabled, reflection weight, complemented alpha, painted
uniform vec4 u_vehicleChannels; // base, mix, reflection, generated reflection
uniform vec4 u_vehicleBaseUv;
uniform vec4 u_vehicleMixUv;
uniform vec4 u_vehicleEnvUv;
uniform vec4 u_vehicleDiffuse;
// x: share of the car still hidden while traffic fades in (#620), dithered;
// 0 (also an unset uniform) draws it whole.
uniform vec4 u_vehicleFade;
uniform vec4 u_vehicleSpec; // rgb, shininess
uniform vec4 u_sunDiff; // rgb, set
uniform vec4 u_sunAmb;
uniform vec4 u_sunSpec;
uniform vec4 u_localLight; // world position, radius
uniform vec4 u_glassCrack; // impact (world), amount: 0 intact, to 1 cracked, 2 shattered
uniform vec4 u_glassAxis;  // the part's x axis (world), pattern seed

float crackHash(float x) { return fract(sin(x * 127.1 + 11.7) * 43758.5453); }

vec2 crackHash2(vec2 cell, float seed)
{
    return fract(sin(vec2(dot(cell, vec2(127.1, 311.7)) + seed,
                          dot(cell, vec2(269.5, 183.3)) + seed * 1.3)) * 43758.5453);
}

// Smooth 1D noise for the cracks' wander.
float crackNoise(float x)
{
    float i = floor(x);
    float f = fract(x);
    return mix(crackHash(i), crackHash(i + 1.0), f * f * (3.0 - 2.0 * f)) * 2.0 - 1.0;
}

// One impact (laminated glass): one of the eight impacts of the crack atlas
// (parts/textures/glass_crack.png, scripts/build_glass_crack_atlas.py)
// projected in the glass plane round `centre`, `size` across its radius,
// turned and mirrored by its seed so no two look alike.
// x: crack, y: the white burst at its centre.
vec2 crackStar(vec2 p, vec2 centre, float size, float seed, float pixel)
{
    vec2 q = p - centre;
    if (dot(q, q) > size * size) return vec2(0.0, 0.0);
    float turn = crackHash(seed * 1.91) * 6.2831853;
    float c = cos(turn);
    float s = sin(turn);
    q = vec2(c * q.x - s * q.y, s * q.x + c * q.y);
    if (crackHash(seed * 3.7) > 0.5) q.x = -q.x;
    // A little stretch: impacts are rarely round.
    q *= vec2(1.0, 0.8 + 0.4 * crackHash(seed * 5.3));
    // One of the atlas's 4 x 2 impacts, picked by the seed.
    float tile = floor(crackHash(seed * 7.7) * 7.999);
    vec2 uv = saturate(q / (2.0 * size) + 0.5);
    uv = (vec2(mod(tile, 4.0), floor(tile / 4.0)) + uv) / vec2(4.0, 2.0);
    float mask = texture2D(s_glassCrack, uv).r;
    float burst = 1.0 - smoothstep(0.0, 0.004 + size * 0.04, length(q));
    return vec2(saturate(mask * 2.4), burst);
}

// A wandering crack from `a` to `b`, the long lines that join two stars.
float crackJoin(vec2 p, vec2 a, vec2 b, float seed, float pixel)
{
    vec2 ab = b - a;
    float len = length(ab);
    if (len < 1e-4) return 0.0;
    vec2 dir = ab / len;
    float along = dot(p - a, dir);
    if (along < 0.0 || along > len) return 0.0;
    float side = dot(p - a, vec2(-dir.y, dir.x));
    float bend = 0.05 * len * crackNoise(along / len * 4.0 + seed) + 0.003 * crackNoise(along * 45.0 + seed);
    float across = abs(side - bend);
    float width = pixel * 0.75 + 0.0004;
    return 1.0 - smoothstep(width * 0.5, width, across);
}

// Distance to the nearest edge between fragments (a Voronoi edge), and
// whether that edge is kept (tempered glass does not show every crack).
vec2 fragmentEdge(vec2 p, float seed)
{
    vec2 base = floor(p);
    vec2 nearest = vec2(0.0, 0.0);
    vec2 nearestCell = vec2(0.0, 0.0);
    float best = 8.0;
    for (int j = -1; j <= 1; ++j)
        for (int i = -1; i <= 1; ++i) {
            vec2 cell = base + vec2(float(i), float(j));
            vec2 to = cell + crackHash2(cell, seed) - p;
            float d = dot(to, to);
            if (d < best) { best = d; nearest = to; nearestCell = cell; }
        }
    float edge = 8.0;
    float keep = 1.0;
    for (int jj = -2; jj <= 2; ++jj)
        for (int ii = -2; ii <= 2; ++ii) {
            vec2 cell = base + vec2(float(ii), float(jj));
            vec2 to = cell + crackHash2(cell, seed) - p;
            vec2 gap = to - nearest;
            if (dot(gap, gap) > 1e-5) {
                float e = dot(0.5 * (nearest + to), normalize(gap));
                if (e < edge) {
                    edge = e;
                    keep = crackHash(dot(cell + nearestCell, vec2(3.7, 11.3)) + seed);
                }
            }
        }
    return vec2(edge, keep);
}

// Broken glass round an impact (#577), in the glass plane. A windscreen
// (laminated, a negative seed) shows one to eight impacts of uneven size
// with long wandering cracks; tempered glass (side windows, lenses) a mesh of small
// fragments of uneven size, with a few long cracks through it. x: crack
// line, y: crazing.
vec2 glassCrack(vec3 worldPos, vec3 worldNormal)
{
    float amount = min(u_glassCrack.w, 1.0);
    if (amount <= 0.0) return vec2(0.0, 0.0);
    vec3 d = worldPos - u_glassCrack.xyz;
    vec3 t = u_glassAxis.xyz - worldNormal * dot(u_glassAxis.xyz, worldNormal);
    if (dot(t, t) < 1e-6) t = cross(worldNormal, vec3(0.0, 1.0, 0.0));
    t = normalize(t);
    vec3 b = cross(worldNormal, t);
    vec2 p = vec2(dot(d, t), dot(d, b));
    float pixel = max(fwidth(length(p)), 0.0003);
    float seed = abs(u_glassAxis.w);
    if (u_glassAxis.w < 0.0) {
        // Two to four impacts of uneven size scattered over the pane, each
        // with long wandering cracks running off in random directions and
        // crossing; the first hit is the largest.
        float base = 0.3 + 0.45 * amount;
        float count = 2.0 + floor(amount * 6.0);
        vec2 result = vec2(0.0, 0.0);
        for (int k = 0; k < 8; ++k) {
            float fk = float(k);
            if (fk >= count) break;
            vec2 centre = k == 0 ? vec2(0.0, 0.0)
                                 : (crackHash2(vec2(seed, fk), seed) - 0.5) * vec2(1.6, 0.7);
            float size = base * (k == 0 ? 1.0 : 0.3 + 0.6 * crackHash(seed + fk * 5.1));
            result = max(result, crackStar(p, centre, size, seed + fk * 17.0, pixel));
            float heading = crackHash(seed + fk * 3.3) * 6.2831853;
            float run = base * (0.8 + 1.6 * crackHash(seed + fk * 7.9));
            vec2 end = centre + vec2(cos(heading), sin(heading) * 0.6) * run;
            result.x = max(result.x, crackJoin(p, centre, end, seed + fk * 11.0, pixel) * 0.9);
        }
        return vec2(result.x, result.y * amount);
    }
    float r = length(p);
    float reach = 0.12 + 0.9 * amount;
    if (r > reach) return vec2(0.0, 0.0);
    // Fragments from about 0.8 to 3 cm, uneven, smallest near the hit.
    float size = (0.008 + 0.022 * saturate(r / reach)) * (0.75 + 0.5 * crackHash(floor(r * 40.0) + seed));
    float zone = reach * (0.3 + 0.45 * amount) * (0.8 + 0.4 * crackNoise(atan2(p.y, p.x) * 3.0 + seed));
    vec2 edge = fragmentEdge(p / size, seed);
    float shown = step(0.25 + 0.5 * saturate(r / zone), edge.y);
    float fragments = shown * (1.0 - smoothstep(pixel * 0.4, pixel * 1.2, edge.x * size)) *
                      (1.0 - smoothstep(zone * 0.6, zone, r));
    vec2 star = crackStar(p, vec2(0.0, 0.0), reach, seed, pixel);
    return vec2(max(fragments, star.x * 0.8), star.y * amount);
}
uniform vec4 u_sunDir; // toward directional light; w>0 present, w=-1 positional interior
vec2 channelUv(float channel, vec2 uv0, vec2 uv1, vec2 uv2)
{
    if (channel > 1.5) return uv2;
    if (channel > 0.5) return uv1;
    return uv0;
}
// Combine pigment and reflection in approximate linear light. Applying
// the probe as an extra light bleaches bright markings on the texture.
vec3 coatedPanel(vec3 pigment, vec3 env, float reflectance, vec3 glint, float sheen)
{
    vec3 broad = u_vehicleSpec.rgb * u_sunSpec.rgb * sheen;
    vec3 body = mix(pigment * pigment, env * env, reflectance);
    return sqrt(body + glint + broad * broad);
}

void main()
{
    // Differentiate the surface before fade or cutout can discard a lane.
    vec3 worldDx = dFdx(v_worldPos), worldDy = dFdy(v_worldPos);
    vec3 n = normalize(v_normal);
    vec3 viewDir = normalize(-v_viewPos);
    bool coated = u_dynamicReflection.w > 0.5;
    float coatAlpha = 0.0;
    if (coated) {
        // Convert authored shininess to microfacet width. Broaden the
        // highlight where the normal varies rapidly inside a pixel.
        vec3 dx = dFdx(n), dy = dFdy(n);
        float variance = min(0.06, 0.2 * (dot(dx, dx) + dot(dy, dy)));
        // The room's area sources supply their own widening.
        float width = u_sunDir.w < -0.5 && u_vehicleLayers.w < 1.5 ? 0.20 : 0.43;
        coatAlpha = sqrt(clamp(width / (u_vehicleSpec.a + 2.0), 0.005, 0.05) + variance);
    }
    // The near interface of a two-sided cabin pane lights the same
    // way from either side. Retain the authored normal for crack UVs.
    vec3 authoredNormal = n;
    if (coated && u_dynamicReflection.y > 0.5 &&
        u_vehicleLayers.w > 2.5 && u_vehicleLayers.w < 3.5 && dot(n, viewDir) < 0.0)
        n = -n;
    // Instanced car parts carry their fade and paint in v_tint; vs_vehicle
    // writes w 0 and a negative tint, so a single part keeps the uniforms.
    float hidden = max(u_vehicleFade.x, v_tint.w);
    if (hidden > 0.001 &&
        fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) < hidden)
        discard;
    vec4 vehicleDiffuse = u_vehicleDiffuse;
    if (v_tint.x >= 0.0)
    {
        if (u_dynamicReflection.z > 1.5) vehicleDiffuse.rgb = v_tint.rgb;
        else if (u_dynamicReflection.z > 0.5) vehicleDiffuse.rgb *= v_tint.rgb;
    }
    vec2 baseUv = channelUv(u_vehicleChannels.x, v_texcoord0, v_texcoord1, v_texcoord2)*u_vehicleBaseUv.xy+u_vehicleBaseUv.zw;
    vec4 base = texture2D(s_texColor, baseUv);
    vec4 detail = texture2D(s_vehicleMix, channelUv(u_vehicleChannels.y, v_texcoord0, v_texcoord1, v_texcoord2)*u_vehicleMixUv.xy+u_vehicleMixUv.zw);
    vec3 albedo = mix(base.rgb, detail.rgb, detail.a*u_vehicleLayers.x)*vehicleDiffuse.rgb;
    // Toward the scene light. Rendered vertices flip Z, so the CPU already
    // flipped it. Without a light resource, the stand-in is (3, 5, 4).
    vec3 lightDir = normalize(mul(u_view, vec4(normalize(
        u_sunDir.w > 0.5 ? u_sunDir.xyz : vec3(3.0, 5.0, -4.0)), 0.0)).xyz);
    float ndl = u_sunDir.w < -0.5 ? 0.0 : max(dot(n, lightDir), 0.0);
    float shade = 0.45+0.55*ndl;
    vec3 fixtureNormal=normalize(mul(u_invView,vec4(n,0.0)).xyz);
    float visibility = sceneShadowVisibility(v_staticShadow, v_worldPos, worldDx, worldDy, true, false);
    // Tyre smoke's shadow (#454) dims the sun on the body too.
    // The paint and glass highlights use the material specular only, not the
    // light's: at night the day cycle zeroes the sun's specular
    // (scene_sun_apply_day_cycle_at), but the set sun below the horizon still
    // lit downward-facing panels (lower bumper, trunk, mirrors) in white
    // patches. Follow the light's specular; a quarter of full luminance
    // already counts as full, so daylight is unchanged.
    float sunUp = u_sunSpec.a > 0.5
        ? saturate(4.0 * dot(u_sunSpec.rgb, vec3(0.2126, 0.7152, 0.0722))) : 1.0;
    float sunVisibility = (u_staticShadowParams.w > 0.5 ? 1.0 : visibility) *
                          smokeShadowTransmit(v_worldPos);
    if (u_sunDir.w > 0.5 && sunVisibility > 0.0 && (ndl > 0.0 || sunUp > 0.0))
        sunVisibility *= surfaceCloudShadow(v_worldPos, normalize(u_sunDir.xyz));
    float sunHighlight = sunVisibility * sunUp;
    float localVisibility = u_staticShadowParams.w > 0.5 ? visibility : 1.0;
    vec3 illum = u_sunDir.w < -0.5 ? u_sunAmb.rgb*ambientVisibility(gl_FragCoord.xy) : u_sunDiff.a > 0.5
        ? daylightDiffuse(outdoorAmbient(u_sunAmb, fixtureNormal.y) * ambientVisibility(gl_FragCoord.xy),
                          u_sunDiff.rgb, ndl * sunVisibility, u_sunAmb.w)
        : vec3(shade, shade, shade);
    float use = step(0.5, u_lightmap.x);
    // A switched-on lamp is full bright; with the HDR scene target (#599) the
    // CPU raises u_lightmap.x above 1 so the glass exceeds the bloom
    // threshold. The present pass still clamps it to 1 without a tonemap.
    illum = mix(illum, vec3(u_lightmap.x, u_lightmap.x, u_lightmap.x), use);
    vec3 localRadiance=vec3(0.0,0.0,0.0),localDir=vec3(0.0,1.0,0.0);
    if (u_localLight.w > 0.0) {
        vec3 delta=mul(u_view,vec4(u_localLight.xyz,1.0)).xyz-v_viewPos;
        localDir=delta*inversesqrt(max(dot(delta,delta),0.001));
        localRadiance=localLightRadiance(delta,u_localLight.w,u_sunDir.w < -0.5);
        illum+=localRadiance*max(dot(n,localDir),0.0)*localVisibility;
    }
    vec3 solarDir=normalize(mul(u_view,vec4(u_interiorSunDir.xyz,0.0)).xyz);
    float solarVisibility=interiorSunVisibility(v_worldPos);
    vec3 solarRadiance=u_interiorSunColor.rgb*solarVisibility;
    illum+=solarRadiance*max(dot(n,solarDir),0.0);
    vec3 fixtureDiffuse,fixtureHighlight;
    vec3 fixtureView=normalize(mul(u_invView,vec4(-v_viewPos,0.0)).xyz);
    bool roomCoat = coated && u_sunDir.w < -0.5;
    fixtureLighting(fixtureNormal,fixtureNormal,fixtureView,v_worldPos,worldDx,worldDy,max(u_vehicleSpec.a,1.0),true,
                    roomCoat ? coatAlpha : 0.0,fixtureDiffuse,fixtureHighlight);
    illum+=fixtureDiffuse;
    float weight = u_vehicleLayers.y;
    if (u_vehicleLayers.z > 0.5) weight *= 1.0 - detail.a;
    float nv = saturate(dot(n, viewDir));
    float fres = (1.0 - nv) * (1.0 - nv) * (1.0 - nv);
    vec3 lampHighlight;
    illum += lampLighting(fixtureNormal, fixtureNormal, fixtureNormal, false, v_worldPos, worldDx, worldDy, fixtureView,
                          coatAlpha, false, lampHighlight);
    vec3 color = albedo * illum;
    vec3 halfDir = lightDir + viewDir;
    halfDir *= inversesqrt(max(dot(halfDir, halfDir), 1e-6));
    float ndh = saturate(dot(n, halfDir));
    float spec = pow(ndh, max(u_vehicleSpec.a, 1.0))*ndl;
    float sheen = pow(ndh, 8.0);
    vec3 localSpecular = vec3(0.0, 0.0, 0.0);
    if (roomCoat) {
        // The room, script point and sun through a window all illuminate
        // the same masked surface. Count each source only once.
        lampHighlight += fixtureHighlight;
        if (u_localLight.w > 0.0 && localVisibility > 0.0)
            lampHighlight += localRadiance * localRadiance * (max(dot(n,localDir),0.0) * localVisibility *
                                               coatResponse(n,viewDir,localDir,coatAlpha));
        if (solarVisibility > 0.0)
            lampHighlight += solarRadiance * u_interiorSunColor.rgb * (max(dot(n,solarDir),0.0) *
                                               coatResponse(n,viewDir,solarDir,coatAlpha));
    } else {
        vec3 localHalf=localDir+viewDir;
        localHalf*=inversesqrt(max(dot(localHalf,localHalf),0.000001));
        localSpecular=u_vehicleSpec.rgb*pow(max(dot(n,localHalf),0.0),max(u_vehicleSpec.a,1.0))
                          *max(dot(n,localDir),0.0)*localRadiance*localVisibility;
        vec3 solarHalf=solarDir+viewDir;
        solarHalf*=inversesqrt(max(dot(solarHalf,solarHalf),0.000001));
        localSpecular+=u_vehicleSpec.rgb*pow(max(dot(n,solarHalf),0.0),max(u_vehicleSpec.a,1.0))
                       *max(dot(n,solarDir),0.0)*solarRadiance;
        localSpecular+=u_vehicleSpec.rgb*fixtureHighlight;
    }
    vec3 directSpecular = u_vehicleSpec.rgb * spec * sunHighlight;
    vec3 coatLight = vec3(0.0, 0.0, 0.0);
    float coatWeight = saturate(2.4 * weight);
    if (coated) {
        // The same shadowed radiance drives both diffuse and highlights.
        // Preserve the sun's hue through sunset. At night there is no
        // below-horizon solar highlight on the bumper or trunk.
        vec3 light = lampHighlight;
        if (ndl > 0.0 && sunHighlight > 0.0)
            light += u_sunSpec.rgb * (ndl * sunHighlight * coatResponse(n, viewDir, lightDir, coatAlpha));
        coatLight = max(light * u_vehicleSpec.rgb * coatWeight, vec3(0.0, 0.0, 0.0));
        directSpecular = sqrt(coatLight);
    } else {
        color += (u_sunDir.w < -0.5 ? vec3(0.0,0.0,0.0)
                  : u_vehicleSpec.rgb*(spec+sheen*0.35)*(1.0-use)*sunHighlight)+localSpecular;
    }
    vec3 environment;
    if (u_dynamicReflection.x > 0.5) {
        vec3 ray = reflect(normalize(v_viewPos), n);
        vec3 worldRay = mul(u_invView, vec4(ray, 0.0)).xyz;
        if (u_reflectionProbe.w > 0.5) {
            vec3 position = mul(u_invView, vec4(v_viewPos, 1.0)).xyz;
            if (all(greaterThanEqual(position, u_reflectionBoxMin.xyz)) &&
                all(lessThanEqual(position, u_reflectionBoxMax.xyz))) {
                // A parallel component must not leave a zero divisor
                // when the point lies on a wall of the projection box.
                vec3 signRay = step(vec3(0.0, 0.0, 0.0), worldRay) * 2.0 - 1.0;
                vec3 epsilon = vec3(1e-7, 1e-7, 1e-7);
                vec3 direction = signRay * max(abs(worldRay), epsilon);
                vec3 nearHit = (u_reflectionBoxMin.xyz - position) / direction;
                vec3 farHit = (u_reflectionBoxMax.xyz - position) / direction;
                // Add the sentinel only to parallel axes. Interpolating
                // from a large distance can round a nearby hit to zero.
                vec3 exitHit = max(nearHit, farHit) + 1e8 * step(abs(worldRay), epsilon);
                float distance = min(exitHit.x, min(exitHit.y, exitHit.z));
                vec3 corrected = position + worldRay * distance - u_reflectionProbe.xyz;
                float length2 = dot(corrected, corrected);
                if (length2 > 1e-8) worldRay = corrected * inversesqrt(length2);
            }
        }
        vec3 capture = u_sunAmb.rgb + (u_sunDir.w < -0.5 ? vec3(0.0,0.0,0.0)
            : u_sunDiff.rgb * (0.06 + 0.28 * saturate(worldRay.y)));
        if (u_dynamicReflection.x < 1.5) {
            if (coated && u_vehicleLayers.w > 0.5 && u_vehicleLayers.w < 1.5) {
                // Each tap covers part of the roughness lobe. Keep the
                // directional taps so the footprint can cross cube edges.
                vec3 axis = abs(worldRay.y) < 0.95 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
                vec3 t = normalize(cross(worldRay, axis));
                vec3 b = cross(worldRay, t);
                float radius = (roomCoat ? 0.04 : 0.075) * coatAlpha;
                // The full angular footprint spans two radii on a
                // 256-texel face with a 90-degree field of view.
                float lod = min(3.0, log2(max(1.0, radius * 256.0)));
                // Average the same five encoded samples in approximate
                // linear light, like the coat and diffuse combination.
                capture = textureCubeLod(s_sceneReflection, worldRay, lod).rgb;
                vec3 left = textureCubeLod(s_sceneReflection, worldRay - t * radius, lod).rgb;
                vec3 right = textureCubeLod(s_sceneReflection, worldRay + t * radius, lod).rgb;
                vec3 up = textureCubeLod(s_sceneReflection, worldRay + b * radius, lod).rgb;
                vec3 down = textureCubeLod(s_sceneReflection, worldRay - b * radius, lod).rgb;
                vec3 sides = left * left + right * right + up * up + down * down;
                capture = sqrt((2.0 * capture * capture + sides) / 6.0);
            } else {
                capture = textureCubeLod(s_sceneReflection, worldRay, 0.0).rgb;
            }
        }
        // Keep dark parts of the scene visible in the reflection without
        // flattening the brighter shapes captured by the cubemap.
        environment = capture + u_sunAmb.rgb * 0.15;
    } else {
        vec2 envUv = channelUv(u_vehicleChannels.z, v_texcoord0, v_texcoord1, v_texcoord2);
        if (u_vehicleChannels.w > 0.5) {
            vec3 ray = reflect(normalize(v_viewPos), n);
            // Stock view-space spheremap with camera heading compensation.
            vec3 look = mtxGetRow(u_view, 2).xyz;
            float yaw = atan2(look.x, look.z);
            envUv = vec2(ray.x*0.5-yaw/3.1415927, -ray.y*0.5+0.5);
        }
        environment = texture2D(s_vehicleEnv, envUv*u_vehicleEnvUv.xy+u_vehicleEnvUv.zw).rgb;
    }
    // ColorMixTex. Texture alpha reveals colour 0. A transparent group
    // drops texels at or under alpha ref 4, so a grille's holes stay open.
    if (u_vehicleLayers.w > 3.5) {
        vec3 mixed = mix(vehicleDiffuse.rgb, base.rgb, base.a);
        float alpha = base.a*vehicleDiffuse.a;
        if (u_lightmap.w > 0.5 && alpha < 4.0/255.0) discard;
        // A shattered lens is gone; the housing behind it stays.
        if (u_glassCrack.w > 1.5) discard;
        vec3 pane = mixed*illum;
        if (u_dynamicReflection.w > 1.5) {
            pane = coatedPanel(pane, environment, coatWeight * coatFresnel(nv), coatLight,
                               0.15 * ndl * sheen * sunHighlight * coatWeight) + localSpecular;
        } else {
            pane += directSpecular + localSpecular;
            if (u_vehicleLayers.w > 4.5) pane += environment*weight;
        }
        if (u_glassCrack.w > 0.0) {
            vec2 crack = glassCrack(v_worldPos, normalize(mul(u_invView, vec4(authoredNormal, 0.0)).xyz));
            vec3 shard = max(illum, vec3(0.35, 0.35, 0.35)) * 0.9 + u_vehicleSpec.rgb * spec * sunHighlight + 0.2;
            pane = mix(pane, shard, max(crack.x, crack.y * 0.6));
            alpha = max(alpha, max(crack.x * 0.9, crack.y * 0.6));
        }
        gl_FragColor = vec4(applyFogShafts(pane, v_worldPos, gl_FragCoord.xy), alpha);
        return;
    }
    // Stock glass is two passes. The lit tint blends by the material
    // alpha. The spheremap times its strength, plus the specular, is added.
    // u_sunDiff.a marks a scene light (setLight or a directional resource).
    if (u_vehicleLayers.w > 2.5) {
        // Single-sided glass uses its authored opacity and reflection once.
        // Retain the previous compensation only for explicitly two-sided glass.
        float faceWeight = u_dynamicReflection.y > 0.5 ? 0.5 : 1.0;
        float transmission = max(1.0 - vehicleDiffuse.a, 0.0);
        float tintAlpha = faceWeight < 1.0 ? 1.0 - sqrt(transmission) : vehicleDiffuse.a;
        vec3 lit = vehicleDiffuse.rgb * illum;
        // A headlight cover names an empty spheremap and borrows the sky.
        // Cabin glass keeps its strength, plus a graze, so it is not a hole.
        float envK = u_vehicleChannels.w > 1.5 ? 0.4 : (1.0+fres*0.5);
        float reflection = weight * envK;
        if (coated) {
            // Fresnel uses the same angle on either side of a pane. The
            // transmitted part loses the reflected share and a small amount
            // to absorption along the refracted path (glass IOR about 1.5).
            float cosine = saturate(abs(dot(n, viewDir)));
            float f = coatFresnel(cosine);
            // A clear pane reflects at both interfaces. The second
            // reflection traverses the tinted sheet twice. Fade its
            // contribution with the original whole-pane transmission.
            if (u_vehicleChannels.w > 0.5 && u_vehicleChannels.w < 1.5)
                f = mix(f, 2.0 * f / (1.0 + f), transmission * transmission);
            float r = coatWeight * f;
            float path = inversesqrt(0.56 + 0.44 * cosine * cosine);
            transmission *= sqrt(1.0 - r) * (1.0 - 0.10 * coatWeight * path);
            reflection = sqrt(r);
        }
        // Split the whole-pane transmission only once. Extra absorption
        // darkens the cabin behind this pane without whitening its tint.
        float alpha = coated ? (faceWeight < 1.0 ? 1.0 - sqrt(transmission) : 1.0 - transmission)
                              : tintAlpha;
        vec3 reflected = environment * reflection;
        vec3 surfaceLight = coated ? sqrt(reflected * reflected + coatLight) : reflected + directSpecular;
        vec3 shine = (surfaceLight + localSpecular) * faceWeight;
        // Shattered glass is gone; cracked glass shows its cracks (#577).
        if (u_glassCrack.w > 1.5) discard;
        vec3 glassColour = lit * tintAlpha + shine;
        if (u_glassCrack.w > 0.0) {
            vec2 crack = glassCrack(v_worldPos, normalize(mul(u_invView, vec4(authoredNormal, 0.0)).xyz));
            float white = max(crack.x, crack.y * 0.6);
            vec3 shard = max(illum, vec3(0.45, 0.45, 0.45)) + u_vehicleSpec.rgb * spec * sunHighlight + 0.3;
            alpha = max(alpha, white * 0.9);
            glassColour = mix(glassColour, shard * alpha, white);
        }
        // Premultiplied glass adds only its covered share of the fog light.
        gl_FragColor = vec4(applyFogShaftsAlpha(glassColour, v_worldPos, gl_FragCoord.xy, alpha), alpha);
        return;
    } else if (u_vehicleLayers.w > 1.5) {
        // Stock chrome: lit colour + env*strength + specular. The 0.5 is the
        // garage light's specular when no scene light has been read yet.
        vec3 lit = vehicleDiffuse.rgb*((u_sunDiff.a > 0.5 || u_sunDir.w < -0.5)
            ? illum
            : (vec3(0.347, 0.347, 0.347)+vec3(0.919, 0.958, 1.0)*ndl));
        color = lit + environment*weight + localSpecular;
        if (coated) color += sqrt(max(lampHighlight * u_vehicleSpec.rgb * coatWeight, vec3(0.0, 0.0, 0.0)));
        vec3 sp = u_sunSpec.a > 0.5 ? u_sunSpec.rgb : vec3(0.5, 0.5, 0.5);
        color += u_vehicleSpec.rgb*pow(ndh, max(u_vehicleSpec.a, 1.0))*sp*step(0.001, ndl)*sunVisibility;
    } else if (u_vehicleLayers.w > 0.5 || coated) {
        if (coated) {
            color = coatedPanel(color, environment, coatWeight * coatFresnel(nv), coatLight,
                                0.15 * ndl * sheen * sunHighlight * coatWeight) + localSpecular;
        } else if (u_dynamicReflection.x > 0.5) {
            float reflectance = clamp(weight * (0.55 + 0.55 * fres), 0.0, 0.72);
            color = mix(color, environment, reflectance);
        } else {
            color += environment*weight*(0.9+fres);
        }
    } else {
        // Half the authored strength, added on the metal color. The full
        // weight paints an exhaust pipe with the room and it reads white.
        color += environment*weight*0.5;
    }
    // A light's opaque lens (#577): cracked, or dark and broken once it
    // has shattered.
    if (u_glassCrack.w > 0.0) {
        vec2 crack = glassCrack(v_worldPos, normalize(mul(u_invView, vec4(authoredNormal, 0.0)).xyz));
        if (u_glassCrack.w > 1.5) color *= 0.22;
        vec3 shard = max(illum, vec3(0.35, 0.35, 0.35)) * 0.9 + u_vehicleSpec.rgb * spec * sunHighlight + 0.2;
        color = mix(color, shard, max(crack.x * 0.55, crack.y * 0.5));
    }
    // Cars fade into the fog like the world (#612).
    gl_FragColor = vec4(applyFogShafts(color, v_worldPos, gl_FragCoord.xy), base.a*vehicleDiffuse.a);
}
