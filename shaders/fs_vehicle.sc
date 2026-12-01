$input v_normal, v_texcoord0, v_texcoord1, v_texcoord2, v_viewPos, v_worldPos, v_staticShadow
#include <bgfx_shader.sh>
SAMPLER2D(s_texColor, 0);
SAMPLER2D(s_vehicleMix, 1);
SAMPLER2D(s_vehicleEnv, 2);
SAMPLER2D(s_vehicleBake, 3);
SAMPLERCUBE(s_sceneReflection, 4);
SAMPLER2DSHADOW(s_staticShadow, 5);
SAMPLER2DSHADOW(s_interiorSun, 6);
SAMPLER2DSHADOW(s_fixtureShadow, 7);
SAMPLER2D(s_sunAperture, 8);
#include "scene_shadow.sh"
#include "ambient_occlusion.sh"
uniform vec4 u_dynamicReflection; // x: reflection mode, y: two-sided material
uniform vec4 u_reflectionProbe;
uniform vec4 u_reflectionBoxMin;
uniform vec4 u_reflectionBoxMax;
uniform vec4 u_lightmap;
uniform vec4 u_lightmapUv;
uniform vec4 u_vehicleLayers; // mix enabled, reflection weight, complemented alpha, painted
uniform vec4 u_vehicleChannels; // base, mix, reflection, generated reflection
uniform vec4 u_vehicleBaseUv;
uniform vec4 u_vehicleMixUv;
uniform vec4 u_vehicleEnvUv;
uniform vec4 u_vehicleDiffuse;
uniform vec4 u_vehicleSpec; // rgb, shininess
uniform vec4 u_sunDiff; // rgb, set
uniform vec4 u_sunAmb;
uniform vec4 u_sunSpec;
uniform vec4 u_localLight; // world position, radius
uniform vec4 u_glassCrack; // impact (world), amount: 0 intact, to 1 cracked, 2 shattered
uniform vec4 u_glassAxis;  // the part's x axis (world), pattern seed

float crackHash(float x) { return fract(sin(x * 127.1 + 11.7) * 43758.5453); }

// Spider-web cracks round a glass impact (#577), in the glass plane: radial
// cracks of random angle and length, broken rings between them, and a milky
// crazed spot at the hit. x: crack line, y: crazing.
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
    float r = length(p);
    float reach = 0.15 + 0.85 * amount;
    if (r > reach) return vec2(0.0, 0.0);
    float seed = u_glassAxis.w;
    float pixel = max(fwidth(r), 0.0004);
    float turn = atan2(p.y, p.x) / 6.2831853 + 0.5;
    const float sectors = 13.0;
    float cell = floor(turn * sectors);
    float crackLine = 0.0;
    for (int k = -1; k <= 1; ++k) {
        float c = cell + float(k);
        float wrapped = mod(c + sectors, sectors);
        float angle = (c + 0.15 + 0.7 * crackHash(wrapped + seed)) / sectors;
        angle += 0.006 * sin(r * 41.0 + wrapped * 3.0) + 0.004 * sin(r * 113.0 + wrapped);
        float reachK = reach * (0.3 + 0.7 * crackHash(wrapped * 3.1 + seed * 1.7));
        float across = abs(fract(turn - angle + 0.5) - 0.5) * 6.2831853 * r;
        float width = pixel * 0.9 + 0.0012 * (1.0 - r / reachK);
        crackLine = max(crackLine, (1.0 - smoothstep(width * 0.5, width, across)) * step(r, reachK));
    }
    // Rings, broken between the radial cracks, closer near the hit.
    float wobble = r * (1.0 + 0.12 * sin(turn * 6.2831853 * 3.0 + seed));
    float spacing = 0.035 + 0.04 * wobble;
    float ring = wobble / spacing;
    float ringIndex = floor(ring);
    float gap = min(fract(ring), 1.0 - fract(ring)) * spacing;
    float sector = mod(cell + sectors, sectors);
    float kept = step(0.5, crackHash(ringIndex * 7.3 + sector * 1.7 + seed)) *
                 step(ringIndex, 1.0 + amount * 6.0);
    crackLine = max(crackLine, kept * (1.0 - smoothstep(pixel * 0.6, pixel * 1.4, gap)) * step(r, reach * 0.75));
    crackLine *= 1.0 - 0.6 * smoothstep(reach * 0.6, reach, r);
    float craze = (1.0 - smoothstep(0.0, 0.025 + 0.07 * amount, r)) * amount;
    return vec2(crackLine, craze);
}
uniform vec4 u_sunDir; // toward directional light; w>0 present, w=-1 positional interior
vec2 channelUv(float channel, vec2 uv0, vec2 uv1, vec2 uv2)
{
    if (channel > 1.5) return uv2;
    if (channel > 0.5) return uv1;
    return uv0;
}
void main()
{
    vec3 n = normalize(v_normal);
    vec2 baseUv = channelUv(u_vehicleChannels.x, v_texcoord0, v_texcoord1, v_texcoord2)*u_vehicleBaseUv.xy+u_vehicleBaseUv.zw;
    vec4 base = texture2D(s_texColor, baseUv);
    vec4 detail = texture2D(s_vehicleMix, channelUv(u_vehicleChannels.y, v_texcoord0, v_texcoord1, v_texcoord2)*u_vehicleMixUv.xy+u_vehicleMixUv.zw);
    vec3 albedo = mix(base.rgb, detail.rgb, detail.a*u_vehicleLayers.x)*u_vehicleDiffuse.rgb;
    // Toward the scene light. Rendered vertices flip Z, so the CPU already
    // flipped it. Without a light resource, the stand-in is (3, 5, 4).
    vec3 lightDir = normalize(mul(u_view, vec4(normalize(
        u_sunDir.w > 0.5 ? u_sunDir.xyz : vec3(3.0, 5.0, -4.0)), 0.0)).xyz);
    float ndl = u_sunDir.w < -0.5 ? 0.0 : max(dot(n, lightDir), 0.0);
    float shade = 0.45+0.55*ndl;
    float visibility = sceneShadowVisibility(v_staticShadow, v_worldPos);
    // Tyre smoke's shadow (#454) dims the sun on the body too.
    float sunVisibility = (u_staticShadowParams.w > 0.5 ? 1.0 : visibility) *
                          smokeShadowTransmit(v_worldPos);
    float localVisibility = u_staticShadowParams.w > 0.5 ? visibility : 1.0;
    vec3 illum = u_sunDir.w < -0.5 ? u_sunAmb.rgb*ambientVisibility(gl_FragCoord.xy) : u_sunDiff.a > 0.5
        ? (u_sunAmb.rgb*ambientVisibility(gl_FragCoord.xy) + u_sunDiff.rgb*ndl*sunVisibility)
        : vec3(shade, shade, shade);
    vec2 raw = channelUv(u_lightmap.z, v_texcoord0, v_texcoord1, v_texcoord2);
    vec2 luv = vec2(((raw.x - 0.5) - u_lightmapUv.z) * u_lightmapUv.x + 0.5,
                    0.5 - ((0.5 - raw.y) - u_lightmapUv.w) * u_lightmapUv.y);
    vec3 bake = texture2D(s_vehicleBake, luv).rgb;
    float use = step(0.5, u_lightmap.x);
    illum = mix(illum, vec3(1.0, 1.0, 1.0), use);
    bake = mix(vec3(1.0, 1.0, 1.0), bake, use);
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
    vec3 fixtureNormal=normalize(mul(u_invView,vec4(n,0.0)).xyz);
    vec3 fixtureView=normalize(mul(u_invView,vec4(-v_viewPos,0.0)).xyz);
    fixtureLighting(fixtureNormal,fixtureView,v_worldPos,max(u_vehicleSpec.a,1.0),true,fixtureDiffuse,fixtureHighlight);
    illum+=fixtureDiffuse;
    illum+=lampLighting(fixtureNormal,v_worldPos);
    vec3 color = albedo*illum*bake;
    vec3 viewDir = normalize(-v_viewPos);
    vec3 halfDir = normalize(lightDir + viewDir);
    float ndh = max(dot(n, halfDir), 0.0);
    float spec = pow(ndh, max(u_vehicleSpec.a, 1.0))*ndl;
    float sheen = pow(ndh, 8.0);
    vec3 localHalf=localDir+viewDir;
    localHalf*=inversesqrt(max(dot(localHalf,localHalf),0.000001));
    vec3 localSpecular=u_vehicleSpec.rgb*pow(max(dot(n,localHalf),0.0),max(u_vehicleSpec.a,1.0))
                      *max(dot(n,localDir),0.0)*localRadiance*localVisibility;
    vec3 solarHalf=solarDir+viewDir;
    solarHalf*=inversesqrt(max(dot(solarHalf,solarHalf),0.000001));
    localSpecular+=u_vehicleSpec.rgb*pow(max(dot(n,solarHalf),0.0),max(u_vehicleSpec.a,1.0))
                   *max(dot(n,solarDir),0.0)*solarRadiance;
    localSpecular+=u_vehicleSpec.rgb*fixtureHighlight;
    color += (u_sunDir.w < -0.5 ? vec3(0.0,0.0,0.0)
              : u_vehicleSpec.rgb*(spec+sheen*0.35)*(1.0-use)*sunVisibility)+localSpecular;
    vec2 envUv = channelUv(u_vehicleChannels.z, v_texcoord0, v_texcoord1, v_texcoord2);
    if (u_vehicleChannels.w > 0.5) {
        vec3 ray = reflect(normalize(v_viewPos), n);
        // Stock view-space spheremap with camera heading compensation.
        vec3 look = mtxGetRow(u_view, 2).xyz;
        float yaw = atan2(look.x, look.z);
        envUv = vec2(ray.x*0.5-yaw/3.1415927, -ray.y*0.5+0.5);
    }
    vec3 environment = texture2D(s_vehicleEnv, envUv*u_vehicleEnvUv.xy+u_vehicleEnvUv.zw).rgb;
    if (u_dynamicReflection.x > 0.5) {
        vec3 ray = reflect(normalize(v_viewPos), n);
        vec3 worldRay = mul(u_invView, vec4(ray, 0.0)).xyz;
        if (u_reflectionProbe.w > 0.5) {
            vec3 position = mul(u_invView, vec4(v_viewPos, 1.0)).xyz;
            if (all(greaterThanEqual(position, u_reflectionBoxMin.xyz)) &&
                all(lessThanEqual(position, u_reflectionBoxMax.xyz))) {
                vec3 direction = sign(worldRay) * max(abs(worldRay), vec3(0.0001, 0.0001, 0.0001));
                vec3 nearHit = (u_reflectionBoxMin.xyz - position) / direction;
                vec3 farHit = (u_reflectionBoxMax.xyz - position) / direction;
                vec3 exitHit = max(nearHit, farHit);
                float distance = min(exitHit.x, min(exitHit.y, exitHit.z));
                worldRay = position + worldRay * distance - u_reflectionProbe.xyz;
            }
        }
        vec3 capture = u_sunAmb.rgb + (u_sunDir.w < -0.5 ? vec3(0.0,0.0,0.0)
            : u_sunDiff.rgb * (0.06 + 0.28 * saturate(worldRay.y)));
        if (u_dynamicReflection.x < 1.5)
            capture = textureCube(s_sceneReflection, worldRay).rgb;
        // Keep dark parts of the scene visible in the reflection without
        // flattening the brighter shapes captured by the cubemap.
        environment = capture + u_sunAmb.rgb * 0.15;
    }
    float weight = u_vehicleLayers.y;
    if (u_vehicleLayers.z > 0.5) weight *= 1.0-detail.a;
    float fres = pow(1.0-max(dot(n, viewDir), 0.0), 3.0);
    // ColorMixTex. Texture alpha reveals colour 0. A transparent group
    // drops texels at or under alpha ref 4, so a grille's holes stay open.
    if (u_vehicleLayers.w > 3.5) {
        vec3 mixed = mix(u_vehicleDiffuse.rgb, base.rgb, base.a);
        float alpha = base.a*u_vehicleDiffuse.a;
        if (u_lightmap.w > 0.5 && alpha < 4.0/255.0) discard;
        // A shattered lens is gone; the housing behind it stays.
        if (u_glassCrack.w > 1.5) discard;
        vec3 pane = mixed*illum*bake;
        pane += (u_vehicleSpec.rgb*spec*sunVisibility+localSpecular);
        if (u_vehicleLayers.w > 4.5) pane += environment*weight;
        if (u_glassCrack.w > 0.0) {
            vec2 crack = glassCrack(v_worldPos, normalize(mul(u_invView, vec4(n, 0.0)).xyz));
            vec3 shard = max(illum, vec3(0.35, 0.35, 0.35)) * 0.9 + u_vehicleSpec.rgb * spec * sunVisibility + 0.2;
            pane = mix(pane, shard, max(crack.x, crack.y * 0.6));
            alpha = max(alpha, max(crack.x * 0.9, crack.y * 0.6));
        }
        gl_FragColor = vec4(pane, alpha);
        return;
    }
    // Stock glass is two passes. The lit tint blends by the material
    // alpha. The spheremap times its strength, plus the specular, is added.
    // u_sunDiff.a marks a scene light (setLight or a directional resource).
    if (u_vehicleLayers.w > 2.5) {
        // Single-sided glass uses its authored opacity and reflection once.
        // Retain the previous compensation only for explicitly two-sided glass.
        float faceWeight = u_dynamicReflection.y > 0.5 ? 0.5 : 1.0;
        float alpha = u_dynamicReflection.y > 0.5
            ? 1.0-sqrt(max(1.0-u_vehicleDiffuse.a, 0.0)) : u_vehicleDiffuse.a;
        vec3 lit = u_vehicleDiffuse.rgb*illum;
        // A headlight cover names an empty spheremap and borrows the sky.
        // Cabin glass keeps its strength, plus a graze, so it is not a hole.
        float envK = u_vehicleChannels.w > 1.5 ? 0.4 : (1.0+fres*0.5);
        vec3 shine = (environment*weight*envK + (u_vehicleSpec.rgb*spec*sunVisibility+localSpecular))*faceWeight;
        // Shattered glass is gone; cracked glass shows its cracks (#577).
        if (u_glassCrack.w > 1.5) discard;
        if (u_glassCrack.w > 0.0) {
            vec2 crack = glassCrack(v_worldPos, normalize(mul(u_invView, vec4(n, 0.0)).xyz));
            float white = max(crack.x, crack.y * 0.6);
            vec3 shard = max(illum, vec3(0.35, 0.35, 0.35)) * 0.9 + u_vehicleSpec.rgb * spec * sunVisibility + 0.2;
            vec3 color = lit*alpha + shine;
            float cover = max(alpha, white * 0.9);
            gl_FragColor = vec4(mix(color, shard * cover, white), cover);
            return;
        }
        gl_FragColor = vec4(lit*alpha + shine, alpha);
        return;
    } else if (u_vehicleLayers.w > 1.5) {
        // Stock chrome: lit colour + env*strength + specular. The 0.5 is the
        // garage light's specular when no scene light has been read yet.
        vec3 lit = u_vehicleDiffuse.rgb*((u_sunDiff.a > 0.5 || u_sunDir.w < -0.5)
            ? illum
            : (vec3(0.347, 0.347, 0.347)+vec3(0.919, 0.958, 1.0)*ndl));
        color = lit + environment*weight + localSpecular;
        vec3 sp = u_sunSpec.a > 0.5 ? u_sunSpec.rgb : vec3(0.5, 0.5, 0.5);
        color += u_vehicleSpec.rgb*pow(ndh, max(u_vehicleSpec.a, 1.0))*sp*step(0.001, ndl)*sunVisibility;
    } else if (u_vehicleLayers.w > 0.5) {
        // Painted panels keep their color and gain the room on top.
        if (u_dynamicReflection.x > 0.5) {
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
        vec2 crack = glassCrack(v_worldPos, normalize(mul(u_invView, vec4(n, 0.0)).xyz));
        if (u_glassCrack.w > 1.5) color *= 0.22;
        vec3 shard = max(illum, vec3(0.35, 0.35, 0.35)) * 0.9 + u_vehicleSpec.rgb * spec * sunVisibility + 0.2;
        color = mix(color, shard, max(crack.x * 0.75, crack.y * 0.5));
    }
    gl_FragColor = vec4(color, base.a*u_vehicleDiffuse.a);
}
