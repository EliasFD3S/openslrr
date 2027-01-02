// fs_mesh's body (#619), shared by fs_mesh.sc and fs_mesh_arr.sc. With
// PROP_ARRAY the material comes from a table row per vertex and the maps
// from texture arrays; otherwise from the draw's uniforms.

#include <bgfx_shader.sh>
#include "prop_lod.sh"

#ifdef PROP_ARRAY
// Map props drawn from texture arrays (#619): the base and mix maps are
// layers, and the section's material is a row of s_propMaterials.
SAMPLER2DARRAY(s_texColor, 0);
SAMPLER2D(s_lightmap, 1);
SAMPLER2DARRAY(s_meshMix, 2);
SAMPLER2D(s_propMaterials, 15);
#else
SAMPLER2D(s_texColor, 0);
SAMPLER2D(s_lightmap, 1);
SAMPLER2D(s_meshMix, 2);
#endif
SAMPLER2DSHADOW(s_staticShadow, 3);
SAMPLER2DSHADOW(s_carDepth, 4);
uniform mat4 u_carDepthMtx;
uniform vec4 u_carDepthParams; // map, texel, bias, contact enable + distant sun strength
SAMPLER2DSHADOW(s_interiorSun, 5);
SAMPLER2DSHADOW(s_fixtureShadow, 7);
SAMPLER2D(s_sunAperture, 8);
#include "scene_shadow.sh"
#include "ambient_occlusion.sh"
uniform vec4 u_sunAmb;
uniform vec4 u_sunDiff; // rgb sunlight, w dry paving response on directional mesh draws
uniform vec4 u_localLight; // world position, radius
uniform vec4 u_sunDir;
// xyz: camera position, w: 0 textured, 1 clear, 2 volumetric.
uniform vec4 u_cloudSky;
uniform vec4 u_cloudWind;
// x: legacy cutout when positive, or -(reference + 1) / 255 for SCX4
// y: unlit (skip ndl — OSD icons)
// z: 0 opaque, 1 texture alpha for blending, 2 alpha-to-coverage;
//    plus 4 for an authored two-sided SCX4 surface (sun lights either face)
uniform vec4 u_alphaTest;
uniform vec4 u_emissive; // x: emitter gain in the HDR scene target (#599)
// Text.changeColor modulate (ARGB → rgba 0..1). Default white.
uniform vec4 u_color;
// x: baked lightmap on. y: diffuse uv set. z: lightmap uv set.
// w: second diffuse uv set + 1, or zero when absent.
uniform vec4 u_lightmap;
// scale.xy, offset.zw. Identity leaves the uv unchanged.
uniform vec4 u_lightmapUv;
// Diffuse and mix maps. scale 0,0 means the draw did not set a transform.
uniform vec4 u_meshBaseUv;
uniform vec4 u_meshMixUv;
#include "fog.sh"

vec2 uvSet(float channel, vec2 uv0, vec2 uv1, vec2 uv2)
{
	if (channel > 1.5) return uv2;
	if (channel > 0.5) return uv1;
	return uv0;
}

vec2 mapUv(vec2 uv, vec4 xf)
{
	vec2 scale = xf.xy;
	if (scale.x == 0.0 && scale.y == 0.0) scale = vec2(1.0, 1.0);
	return uv * scale + xf.zw;
}

#include "fog_shafts.sh"

// Share of the light along `ray` that crosses the cloud layer (#612): the
// sky's density without its lighting, in fewer steps. The sun probe uses it.
float cloudTransmittance(vec3 ray, float jitter)
{
	float cover = u_cloudWind.z;
	if (ray.y <= 0.08 || cover < 0.02) return 1.0;
	float overcast = smoothstep(0.55, 1.0, cover);
	float start = max(0.0, (650.0 - u_cloudSky.y) / ray.y);
	float stop = min(12000.0, (1130.0 - u_cloudSky.y) / ray.y);
	float stepLength = (stop - start) / 24.0;
	if (stepLength <= 0.0) return 1.0;
	float transmission = 1.0;
	for (int i = 0; i < 24; ++i) {
		vec3 p = u_cloudSky.xyz + ray * (start + (float(i) + jitter) * stepLength);
		transmission *= exp(-cloudDensityAt(p, u_cloudWind.xy, cover) * stepLength * 0.006 * (1.0 + 1.5 * overcast));
		if (transmission < 0.01) break;
	}
	// renderSky fades the clouds out toward the horizon; match it.
	return mix(1.0, transmission, smoothstep(0.08, 0.24, ray.y));
}

#ifndef PROP_ARRAY
// Ground only. Evaluate in the interpolated chassis frame so the penumbra
// follows banking, suspension and fitted tyres without a scene-depth pass.
// X is the existing all-light contact multiplier. Y occludes direct
// sunlight only, with the complementary weight of the near depth map.
vec2 vehicleContact(vec3 world, float sunWeight)
{
    ivec2 cell = ivec2(floor(world.xz * 0.5)) & ivec2(127, 127);
    uvec4 bits = uvec4(lightData(cell.x, 6)) & uvec4(lightData(128 + cell.y, 6));
    uvec2 cars = uvec2(bits.x | (bits.y << 16u), bits.z | (bits.w << 16u));
    float occlusion = 0.0, projected = 0.0;
    for (int k = 0; k < 64; ++k) {
        int i;
        if (cars.x != 0u) {
            i = firstLamp(cars.x);
            cars.x &= cars.x - 1u;
        } else if (cars.y != 0u) {
            i = 32 + firstLamp(cars.y);
            cars.y &= cars.y - 1u;
        } else {
            break;
        }
        vec4 origin = lightData(i*4, 4);
        vec3 d = world - origin.xyz;
        if (abs(d.x) > 128.0 || abs(d.z) > 128.0) continue;
        vec4 right = lightData(i*4 + 1, 4);
        vec4 forward = lightData(i*4 + 2, 4);
        // The world Z reflection reverses the handedness of these axes.
        float h = dot(d, cross(right.xyz, forward.xyz));
        if (h < -1.35 || h > 0.35) continue;
        vec2 p = vec2(dot(d, right.xyz), dot(d, forward.xyz));
        vec2 extent = vec2(right.w, forward.w);
        vec4 sweep = lightData(i*4 + 3, 4);
        if (sunWeight > 0.0 && abs(h) < 0.35 && sweep.z > 0.0) {
            // Sweeping a rectangle along a segment adds just one
            // separating axis, perpendicular to the light's travel.
            // Move the receiver onto the tyre plane along that ray.
            vec2 core = max(extent - 0.16, vec2(0.0, 0.0));
            vec2 q = abs(p + sweep.xy * (h - sweep.z)) - core - abs(sweep.xy) * sweep.z;
            float outside = max(q.x, q.y);
            if (outside < 0.32 && origin.w > projected) {
                vec2 axis = vec2(-sweep.y, sweep.x);
                float slope2 = dot(axis, axis);
                float side = abs(dot(p, axis)) - dot(core, abs(axis));
                outside = max(outside, side * inversesqrt(max(slope2, 1e-5)));
                float shadow = (1.0 - smoothstep(0.0, 0.32, outside))
                             * (1.0 - smoothstep(0.12, 0.35, abs(h)))
                             * (1.0 - smoothstep(9.0, 36.0, slope2));
                projected = max(projected, origin.w * shadow);
            }
        }
        // The grid covers the swept silhouette even inside the near
        // map and in shade. Avoid the tyre reads beyond the contact area.
        if (any(greaterThan(abs(p), extent + sweep.w))) continue;
        vec2 q = abs(p) - extent + 0.45;
        float edge = length(max(q, vec2(0.0, 0.0))) + min(max(q.x, q.y), 0.0) - 0.45;
        float body = (1.0 - smoothstep(-0.7, 0.55, edge))
                   * (1.0 - smoothstep(0.12, 1.35, -h))
                   * (1.0 - smoothstep(0.10, 0.35, h));
        if (origin.w * (0.52 * body + 0.42) <= occlusion) continue;
        float patchShade = 0.0;
        for (int j = 0; j < 4; ++j) {
            vec4 t = lightData(i*4 + j, 5);
            if (t.w <= 0.0) continue;
            vec2 offset = (p - t.xz) / vec2(t.w + 0.25, 0.47);
            float tyre = (1.0 - smoothstep(0.08, 1.0, dot(offset, offset)))
                        * (1.0 - smoothstep(0.10, 0.35, abs(h - t.y)));
            patchShade = max(patchShade, tyre);
        }
        occlusion = max(occlusion, origin.w * (0.52 * body + 0.42 * patchShade));
        if (occlusion >= 0.78 && sunWeight <= 0.0) break;
    }
    return vec2(1.0 - min(0.78, occlusion), sunWeight * projected);
}
#endif

void main()
{
	// Differentiate the surface before fade or cutout can discard a lane.
	vec3 worldDx = dFdx(v_worldPos), worldDy = dFdy(v_worldPos);
#ifdef PROP_ARRAY
	// Rows of the section's material (bgfx_prop_arrays.cpp, kPropMaterialRows).
	int material = int(v_material + 0.5);
	vec4 alphaTest = texelFetch(s_propMaterials, ivec2(0, material), 0);
	// Most sections only need one read. Keep the texture sample outside
	// this branch so the implicit UV derivatives span the whole quad.
	vec4 channels = vec4(alphaTest.y - 2.0, 0.0, 0.0, 0.0);
	vec4 baseUv = vec4(1.0, 1.0, 0.0, 0.0);
	if (alphaTest.y > 1.5) {
		alphaTest.y = 0.0;
	} else {
		channels = texelFetch(s_propMaterials, ivec2(1, material), 0);
		baseUv = texelFetch(s_propMaterials, ivec2(2, material), 0);
	}
	float baseChannel = channels.y;
	float mixChannel = channels.w;
	vec4 matColor = vec4(1.0, 1.0, 1.0, 1.0);
#define SAMPLE_BASE(uv) texture2DArray(s_texColor, vec3(uv, channels.x))
#define SAMPLE_MIX(uv) texture2DArray(s_meshMix, vec3(uv, channels.z))
#else
	vec4 alphaTest = u_alphaTest;
	float baseChannel = u_lightmap.y;
	float mixChannel = u_lightmap.w;
	vec4 baseUv = u_meshBaseUv;
	vec4 mixUv = u_meshMixUv;
	vec4 matColor = u_color;
#define SAMPLE_BASE(uv) texture2D(s_texColor, uv)
#define SAMPLE_MIX(uv) texture2D(s_meshMix, uv)
	// A negative tint alpha is a traffic car fading in (#620): -alpha of it is
	// drawn, dithered; it is otherwise opaque.
	if (matColor.a < 0.0) {
		if (fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) >= -matColor.a)
			discard;
		matColor.a = 1.0;
	}
	if (alphaTest.y > 4.5) {
		// Sun probe (#612): an occlusion query counts the samples of a small
		// quad on the sun that pass the depth test (sky only) and survive this
		// discard, dithered by the cloud transmittance toward the sun.
		float jitter = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
		float clear = alphaTest.x > 0.5
		    ? cloudTransmittance(normalize(v_worldPos - u_cloudSky.xyz), jitter) : 1.0;
		if (clear <= jitter) discard;
		gl_FragColor = vec4(0.0, 0.0, 0.0, 0.0);
		return;
	}
    if(alphaTest.y>3.5) {
        vec2 uv=mapUv(uvSet(baseChannel,v_texcoord0,v_texcoord1,v_texcoord2),baseUv);
        gl_FragColor=vec4(gl_FragCoord.z,1.0-SAMPLE_BASE(uv).a,0.0,1.0);
        return;
    }
#endif
	vec3 face = cross(worldDx, worldDy);
	bool twoSided = alphaTest.z > 3.5;
	float coverage = twoSided ? alphaTest.z - 4.0 : alphaTest.z;
	vec3 n = normalize(v_normal);
	float ndl = max(abs(dot(n, normalize(vec3(0.35, 0.85, 0.45)))), 0.22);
#ifdef PROP_ARRAY_BASE_ONLY
	vec4 tex = SAMPLE_BASE( mapUv(v_texcoord0, baseUv));
#else
	vec4 tex = SAMPLE_BASE( mapUv(uvSet(baseChannel, v_texcoord0, v_texcoord1, v_texcoord2), baseUv));
	if (mixChannel > 0.5) {
#ifdef PROP_ARRAY
		vec4 mixUv = texelFetch(s_propMaterials, ivec2(3, material), 0);
#endif
		vec4 layer = SAMPLE_MIX( mapUv(uvSet(mixChannel - 1.0, v_texcoord0, v_texcoord1, v_texcoord2), mixUv));
		tex.rgb = mix(tex.rgb, layer.rgb, layer.a);
	}
#endif
	// MSAA coverage must retain both sides of the authored cutoff. A hard
	// discard first would remove the partially covered edge samples.
	if (coverage < 1.5 && ((alphaTest.x > 0.5 && tex.a < 0.5)
		|| (alphaTest.x < 0.0 && tex.a * 255.0 <= -alphaTest.x * 255.0 - 1.0)))
		discard;
	float light = (alphaTest.y > 0.75) ? 1.0 : ((alphaTest.y > 0.25) ? 0.65 + 0.35 * ndl : ndl);
	float outA = (coverage > 0.5) ? tex.a : 1.0;
	if (coverage > 1.5) {
		float cutoff = (-alphaTest.x * 255.0 - 1.0) / 255.0;
		// Centre the pixel footprint on the cutoff: alpha == cutoff covers
		// half the samples. The old one-sided ramp eroded thin leaves as
		// derivatives grew with distance. Evaluate derivatives before clipping.
		float width = max(fwidth(tex.a), 1.0 / 255.0);
		outA = tex.a > 0.0 ? saturate((tex.a - cutoff) / width + 0.5) : 0.0;
		// Zero alpha covers no samples. Reject only after computing the
		// ramp so the silhouette keeps every partially covered sample.
		if (outA <= 0.0) discard;
	}
#if defined(PROP_ARRAY) && !defined(PROP_ARRAY_BASE_ONLY)
	if (alphaTest.w < -1.5) matColor = texelFetch(s_propMaterials, ivec2(4, material), 0);
#endif
	applyPropLod(v_tint.w, gl_FragCoord.xy);
	vec3 tint = matColor.rgb;
	// The instanced prop path carries the placement colour here (1 elsewhere).
	vec3 placement = v_tint.rgb;
#ifndef PROP_ARRAY_BASE_ONLY
	if (alphaTest.w < -4.5) {
		// Specular ColorMixTex, including an opaque fabric with lettering.
		tex.rgb = mix(tint * placement, tex.rgb, tex.a);
		tint = vec3(1.0, 1.0, 1.0);
		placement = vec3(1.0, 1.0, 1.0);
	} else if (alphaTest.w < -2.5) {
		tex.rgb *= v_color0.rgb;
	} else if (alphaTest.w < -1.5) {
		// ColorMixTex. A wall atlas is a flat field plus the courses in alpha.
		// Its color channel also has a black seam, and that seam repeats as a
		// dark band across the facade. A chromatic texel is a sign or a poster
		// and still mixes over the wall.
		float chroma = max(tex.r, max(tex.g, tex.b)) - min(tex.r, min(tex.g, tex.b));
		vec3 detail = mix(vec3(1.0, 1.0, 1.0), tex.rgb, step(0.08, chroma));
		tex.rgb = mix(tint * placement, detail, tex.a);
		tint = vec3(1.0, 1.0, 1.0);
		placement = vec3(1.0, 1.0, 1.0);
	} else if (alphaTest.w < -0.5) {
		// City window textures provide the mix weight for the vertex-coloured wall.
		tex.rgb = mix(v_color0.rgb, tex.rgb, tex.a);
	}
#endif
#ifndef PROP_ARRAY
	else if (alphaTest.w > 1.5) {
		// ColorMixTex over white diffuse, in premultiplied alpha space.
		tex.rgb = mix(vec3(tex.a, tex.a, tex.a), tex.rgb, tex.a);
	} else if (alphaTest.w > 0.5) {
		tint = mix(matColor.rgb, vec3(1.0, 1.0, 1.0), tex.a);
	}
	// An additive mask contributes only its own light. The underlying wall
	// already carries its illuminated colour, shadows and fog inscatter.
	if (alphaTest.y > 1.5) {
		vec2 emissionUv = mapUv(uvSet(u_lightmap.z, v_texcoord0, v_texcoord1, v_texcoord2), u_lightmapUv);
		vec3 emission = texture2D(s_lightmap, emissionUv).rgb;
		vec3 glow = tex.rgb * tint * placement * emission;
		gl_FragColor = vec4(glow * (u_emissive.x * fogTransmission(v_worldPos)), outA * matColor.a);
		return;
	}
#endif
	// Stock maps bake the sun into a second texture. Dynamic lights
	// replace that image, leaving its sampler for emission masks only.
	// The array path draws instanced props, never ground polygons.
#ifdef PROP_ARRAY
	float paving = 0.0;
#else
	float paving = u_sunDir.w > 0.5 ? u_sunDiff.w : 0.0;
#endif
	vec3 roadView = vec3(0.0, 0.0, 0.0);
	vec3 roadAmbient = vec3(0.0, 0.0, 0.0);
	vec3 roadSun = vec3(0.0, 0.0, 0.0);
	// Rough asphalt has a wide highlight. Use the eye of this view,
	// including cube faces, and keep grass strips in the atlas matte.
	if (paving > 0.0) {
		roadView = normalize(mul(u_invView, vec4(0.0, 0.0, 0.0, 1.0)).xyz - v_worldPos);
		float grass = smoothstep(0.025, 0.085, tex.g - 0.5 * (tex.r + tex.b));
		// Keep warm painted lines out of the grass mask.
		grass *= smoothstep(-0.04, 0.0, tex.g - tex.r);
		paving *= smoothstep(0.65, 0.9, n.y) * (1.0 - grass);
	}
	vec3 sun = vec3(0.0, 1.0, 0.0);
	float sunCosine = 1.0;
	if (u_sunDir.w > 0.5) {
		sun = normalize(u_sunDir.xyz);
		// A two-sided card (Track Wizard foliage) has one normal, bent up
		// toward its authored front. With the sun behind that front, the
		// card went dark while its crossing card stayed lit. The sun lights
		// whichever face it reaches: mirror the normal through the card.
		vec3 sunNormal = n;
		float faceLength = length(face);
		if (twoSided && faceLength > 1e-12) {
			vec3 f = face / faceLength;
			float across = dot(n, f);
			if (across * dot(sun, f) < 0.0) sunNormal = n - 2.0 * across * f;
		}
		sunCosine = max(dot(sunNormal, sun), 0.0);
	}
	// Direct light vanishes on a back-facing receiver. Positional lights
	// and the fallback shading still need their own visibility terms.
	bool receiveSun = sunCosine > 0.0;
#ifdef PROP_ARRAY_BASE_ONLY
	// The fitted shadow field always uses the full vertex layout.
	float visibility = sceneShadowVisibility(vec3(0.0, 0.0, 0.0), v_worldPos, worldDx, worldDy, receiveSun, twoSided);
#else
	float visibility = sceneShadowVisibility(v_staticShadow, v_worldPos, worldDx, worldDy, receiveSun, twoSided);
#endif
	float sunVisibility = u_staticShadowParams.w > 0.5 ? 1.0 : visibility;
	float carVisibility = 1.0, carCoverage = 0.0, occluded = 0.0;
	float smokeTransmit = receiveSun ? smokeShadowTransmit(v_worldPos) : 1.0;
#ifndef PROP_ARRAY
	bool groundReceiver = u_carDepthParams.w > 0.5 && face.y * face.y >= 0.16 * dot(face, face);
	float distantSun = groundReceiver && receiveSun && u_sunDir.w > 0.5 && sunVisibility > 0.0
	                 ? max(u_carDepthParams.w - 1.0, 0.0) : 0.0;
#endif
	if (receiveSun && u_carDepthParams.x > 0.5) {
		vec3 p = mul(u_carDepthMtx, vec4(v_worldPos, 1.0)).xyz;
		float edge = min(min(p.x, 1.0 - p.x), min(p.y, 1.0 - p.y));
		if (edge > u_carDepthParams.y && p.z > 0.0 && p.z < 1.0) {
			vec2 offset = vec2(u_carDepthParams.y, 0.0);
			float depth = p.z - u_carDepthParams.z;
			float samples = shadow2D(s_carDepth, vec3(p.xy + offset.xy, depth))
			              + shadow2D(s_carDepth, vec3(p.xy - offset.xy, depth))
			              + shadow2D(s_carDepth, vec3(p.xy + offset.yx, depth))
			              + shadow2D(s_carDepth, vec3(p.xy - offset.yx, depth));
			occluded = 1.0 - samples * 0.25;
			carVisibility -= occluded * smoothstep(0.005, 0.06, edge);
#ifndef PROP_ARRAY
			// A caster can leave the light's depth interval before
			// its receiver. Let a footprint fill missing occlusion.
			edge = min(edge, min(0.5 * (p.z - 0.05), 1.0 - p.z));
			carCoverage = smoothstep(0.005, 0.06, edge);
#endif
		}
	}
#ifndef PROP_ARRAY
	vec2 footprint = vec2(1.0, 0.0);
	if (groundReceiver) {
		footprint = vehicleContact(v_worldPos, distantSun * (1.0 - carCoverage));
		// Keep every valid map shadow even near the depth clip planes.
		carVisibility = min(carVisibility, 1.0 - (occluded * carCoverage + footprint.y));
	}
#endif
	float localVisibility = u_staticShadowParams.w > 0.5 ? visibility : 1.0;
	vec3 illumination = vec3(light, light, light) * sunVisibility *
	                    mix(0.55, 1.0, carVisibility) * mix(0.55, 1.0, smokeTransmit);
	if (u_sunDir.w < -0.5) illumination = u_sunAmb.rgb * ambientVisibility(gl_FragCoord.xy);
	else if (u_sunDir.w > 0.5) {
		float direct = sunCosine * min(sunVisibility, carVisibility) * smokeTransmit;
		// Only sunlit receivers need the procedural noise along the sun ray.
		// The derivative-based shadow lookup above stays outside this branch.
		if (direct > 0.0) direct *= surfaceCloudShadow(v_worldPos, sun);
		roadAmbient = outdoorAmbient(u_sunAmb, n.y) * ambientVisibility(gl_FragCoord.xy);
		illumination = daylightDiffuse(roadAmbient, u_sunDiff.rgb, direct, u_sunAmb.w);
		if (paving > 0.0 && direct > 0.0)
			roadSun = u_sunDiff.rgb * u_sunDiff.rgb * direct * coatResponse(n, roadView, sun, 0.5);
	}
	if (u_localLight.w > 0.0) {
		vec3 delta = u_localLight.xyz - v_worldPos;
		float d2 = dot(delta, delta);
		float facing = max(dot(n, delta * inversesqrt(max(d2, 0.001))), 0.0);
		illumination += localLightRadiance(delta,u_localLight.w,u_sunDir.w < -0.5)*facing*localVisibility;
	}
    vec3 fixtureDiffuse,fixtureHighlight;
    fixtureLighting(n,vec3(0.0,1.0,0.0),v_worldPos,worldDx,worldDy,1.0,false,0.0,fixtureDiffuse,fixtureHighlight);
    illumination+=fixtureDiffuse;
    // Cutout cards (grass, bushes, leaves) have normals that face a side of
    // the card, not the plant: a headlight at bumper height lit them like a
    // wall while the ground beside them stayed grazing-dark. Lamps light them
    // as the ground they stand on.
    bool cutoutCard=alphaTest.x>0.5 || alphaTest.x<0.0;
	vec3 lampSpecular;
	vec3 lamps = lampLighting(cutoutCard ? vec3(0.0, 1.0, 0.0) : n, v_worldPos,
	                           worldDx, worldDy, roadView, paving > 0.0 ? 0.5 : 0.0, true, lampSpecular);
	illumination += lamps;
	illumination += interiorSunDiffuse(n,v_worldPos);
	vec3 shaded = tex.rgb * tint * placement * illumination;
#ifndef PROP_ARRAY
	if (paving > 0.0) {
		// A rough surface reflects a broad patch of sky near the horizon.
		// The same lamp samples already include cones and occlusion.
		// Mix diffuse and reflected light in approximate linear space.
		float r = paving * (0.016 + 0.20 * coatFresnel(dot(n, roadView)));
		vec3 energy = mix(shaded * shaded, roadAmbient * roadAmbient, r);
		vec3 highlights = roadSun + lampSpecular;
		shaded = sqrt(energy + 0.24 * paving * highlights);
	}
	shaded *= footprint.x;
	if (abs(alphaTest.w + 4.0) < 0.5) shaded *= interiorSunVisibility(u_cloudSky.xyz);
	// Self-lit fixtures use their authored HDR gain.
	if (abs(alphaTest.y - 1.25) < 0.05) shaded *= u_emissive.x;
#endif
	// Opaque vertex-colour walls share y = 1 with the OSD and flares.
	bool mixedWall = alphaTest.w < -0.5 && alphaTest.w > -2.5 && coverage < 0.5;
	if (alphaTest.y < 0.9 || alphaTest.y > 1.1 || mixedWall)
		shaded = applyFogShafts(shaded, v_worldPos, gl_FragCoord.xy);
	gl_FragColor = vec4(shaded, outA * matColor.a);
}
