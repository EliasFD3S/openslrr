// fs_mesh's body (#619), shared by fs_mesh.sc and fs_mesh_arr.sc. With
// PROP_ARRAY the material comes from a table row per vertex and the maps
// from texture arrays; otherwise from the draw's uniforms.

#include <bgfx_shader.sh>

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
uniform vec4 u_carDepthParams;
SAMPLER2DSHADOW(s_interiorSun, 5);
SAMPLER2DSHADOW(s_fixtureShadow, 7);
SAMPLER2D(s_sunAperture, 8);
#include "scene_shadow.sh"
#include "ambient_occlusion.sh"
uniform vec4 u_sunAmb;
uniform vec4 u_sunDiff;
uniform vec4 u_localLight; // world position, radius
uniform vec4 u_sunDir;
// xyz: camera position, w: 0 textured, 1 clear, 2 volumetric.
uniform vec4 u_cloudSky;
uniform vec4 u_cloudWind;
uniform vec4 u_cloudParams; // x cirrus amount, y sky quality (1 high, 0 low) (#612)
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

#include "clouds.sh"
#include "fog_shafts.sh"

// Perez luminance distribution, as used by bgfx example 36-sky.
float daylightDistribution(float cosZenith, float cosSun)
{
	const float turbidity = 2.4;
	float a = 0.1787 * turbidity - 1.4630;
	float b = -0.3554 * turbidity + 0.4275;
	float c = -0.0227 * turbidity + 5.3251;
	float d = 0.1206 * turbidity - 2.5771;
	float e = -0.0670 * turbidity + 0.3703;
	float angle = acos(clamp(cosSun, -1.0, 1.0));
	return (1.0 + a * exp(b / max(cosZenith, 0.04))) *
	       (1.0 + c * exp(d * angle) + e * cosSun * cosSun);
}

float cloudDensity(vec3 p)
{
	// The sky's field: wind offset and the weather's cover (clouds.sh).
	return cloudDensityAt(p, u_cloudWind.xy, u_cloudWind.z);
}

// Two grids whose scales are not multiples, with a drift that leaves the cell,
// so the points do not sit on rows.
float starField(vec2 sphere, vec2 scale, float seed)
{
	vec2 grid = sphere * scale;
	vec2 cell = floor(grid);
	vec2 jitter = vec2(cloudHash(vec3(cell, seed + 3.1)), cloudHash(vec3(cell, seed + 8.7)));
	vec2 drift = vec2(cloudHash(vec3(cell, seed + 17.0)),
	                  cloudHash(vec3(cell, seed + 29.0))) - vec2(0.5, 0.5);
	float dist = length(fract(grid) - (jitter + drift * 1.15));
	float size = mix(0.012, 0.07, cloudHash(vec3(cell, seed + 4.0)));
	float spark = 1.0 - smoothstep(size * 0.2, size, dist);
	float bright = mix(0.2, 1.0, cloudHash(vec3(cell, seed + 13.0)));
	return spark * step(0.994, cloudHash(vec3(cell, seed))) * bright;
}

// Henyey-Greenstein, normalised so the sphere average is 1.
float cloudPhase(float mu, float g)
{
	return (1.0 - g * g) / pow(max(1.0 + g * g - 2.0 * g * mu, 1e-4), 1.5);
}

// High cirrus (#612): a thin sheet at 8 km of noise stretched along the wind,
// lit by the sun with strong forward scattering.
vec3 addCirrus(vec3 sky, vec3 ray, vec3 sun, vec3 sunColour, vec3 ambient, float day)
{
	float amount = u_cloudParams.x;
	if (amount <= 0.0 || ray.y < 0.02) return sky;
	float t = (8000.0 - u_cloudSky.y) / ray.y;
	vec2 at = u_cloudSky.xz + ray.xz * t - u_cloudWind.xy * 2.5;
	vec2 along = normalize(u_cloudWind.xy + vec2(1e-3, 0.0));
	vec2 uv = vec2(dot(at, along), dot(at, vec2(-along.y, along.x))) * vec2(0.0001, 0.0004);
	float n = cloudNoise(vec3(uv, 1.7)) * 0.5 + cloudNoise(vec3(uv * 2.1, 3.1)) * 0.25 +
	          cloudNoise(vec3(uv * 4.3, 5.3)) * 0.15 + cloudNoise(vec3(uv * 9.7, 7.9)) * 0.1;
	float sheet = smoothstep(mix(0.68, 0.38, amount), 0.85, n) * min(amount * 1.8, 1.0);
	sheet *= smoothstep(0.02, 0.2, ray.y);
	float mu = dot(ray, sun);
	vec3 lit = ambient * 1.1 + sunColour * (0.35 + 0.25 * cloudPhase(mu, 0.75)) * day;
	return mix(sky, lit, sheet * 0.65);
}

// Share of the light along `ray` that crosses the cloud layer (#612): the
// sky's density without its lighting, in fewer steps. The sun probe uses it.
float cloudTransmittance(vec3 ray, float jitter)
{
	float cover = u_cloudWind.z;
	if (ray.y < 0.04 || cover < 0.02) return 1.0;
	float overcast = smoothstep(0.55, 1.0, cover);
	float start = max(0.0, (650.0 - u_cloudSky.y) / ray.y);
	float stop = min(12000.0, (1130.0 - u_cloudSky.y) / ray.y);
	float stepLength = (stop - start) / 24.0;
	if (stepLength <= 0.0) return 1.0;
	float transmission = 1.0;
	for (int i = 0; i < 24; ++i) {
		vec3 p = u_cloudSky.xyz + ray * (start + (float(i) + jitter) * stepLength);
		transmission *= exp(-cloudDensity(p) * stepLength * 0.006 * (1.0 + 1.5 * overcast));
		if (transmission < 0.01) break;
	}
	// renderSky fades the clouds out toward the horizon; match it.
	return mix(1.0, transmission, smoothstep(0.08, 0.24, ray.y));
}

vec3 renderSkyClouds(vec3 ray, vec2 pixel)
{
	vec3 sun = u_sunDir.w > 0.5 ? normalize(u_sunDir.xyz) : normalize(vec3(0.3, 0.8, 0.2));
	// Elevation, not the sun colour. The colour is already multiplied by a
	// short daylight ramp, which skipped the orange band.
	float day = smoothstep(-0.04, 0.42, sun.y);
	float twilight = smoothstep(-0.16, 0.02, sun.y) * (1.0 - smoothstep(0.04, 0.38, sun.y));
	vec3 horizon = mix(vec3(0.07, 0.09, 0.14), vec3(0.57, 0.73, 0.86), day);
	horizon = mix(horizon, vec3(0.95, 0.42, 0.14), twilight);
	vec2 sunFlat = sun.xz;
	vec2 rayFlat = ray.xz;
	float sunLen = length(sunFlat);
	float rayLen = length(rayFlat);
	float towardSun = sunLen > 0.001 && rayLen > 0.001
	    ? saturate(dot(rayFlat / rayLen, sunFlat / sunLen)) : 0.0;
	float band = twilight * (1.0 - smoothstep(0.0, 0.34, ray.y)) * towardSun;
	horizon = mix(horizon, vec3(1.0, 0.36, 0.08), band * 0.9);
	vec3 zenith = mix(vec3(0.01, 0.02, 0.05), vec3(0.12, 0.33, 0.65), day);
	zenith = mix(zenith, vec3(0.28, 0.16, 0.22), twilight * 0.45);
	vec3 sky = mix(horizon, zenith, sqrt(saturate(ray.y)));
	float luminance = daylightDistribution(ray.y, dot(ray, sun)) /
	                  max(daylightDistribution(1.0, sun.y), 0.05);
	sky *= mix(1.0, clamp(sqrt(luminance), 0.65, 1.75), day);
	// Weather (#612): overcast turns the dome into a flat grey, a little
	// brighter overhead; haze whitens the horizon.
	float cover = u_cloudWind.z;
	float overcast = smoothstep(0.55, 1.0, cover);
	vec3 greyDome = mix(vec3(0.035, 0.04, 0.05), vec3(0.56, 0.59, 0.63), day)
	              * mix(0.82, 1.08, sqrt(saturate(ray.y)));
	sky = mix(sky, greyDome, overcast * 0.85);
	vec3 hazeColor = mix(vec3(0.05, 0.06, 0.08), vec3(0.74, 0.77, 0.8), day);
	float hazeBand = pow(1.0 - saturate(ray.y), 4.0);
	sky = mix(sky, hazeColor, saturate(u_cloudWind.w * (0.35 + 0.65 * hazeBand)));
	vec2 sphere = vec2(atan2(ray.z, ray.x), asin(clamp(ray.y, -1.0, 1.0)));
	float stars = starField(sphere, vec2(210.0, 97.0), 61.0)
	            + starField(sphere, vec2(347.0, 151.0), 19.0);
	stars *= (1.0 - smoothstep(-0.04, 0.22, sun.y)) * smoothstep(0.02, 0.16, ray.y) * (1.0 - overcast);
	sky += vec3(0.73, 0.82, 1.0) * stars;
	float alignment = dot(ray, sun);
	float disc = smoothstep(0.99990, 0.99996, alignment);
	float glow = pow(saturate(alignment), 96.0);
	sky += u_sunDiff.rgb * (disc * 4.0 + glow * 0.45) * smoothstep(-0.04, 0.16, sun.y) * (1.0 - overcast);
	if (u_cloudSky.w < 1.5) return sky;
	// Bounded sun colour: saturated white clouds would merge into a blanket.
	float sunPeak = max(max(u_sunDiff.r, u_sunDiff.g), u_sunDiff.b);
	vec3 cloudSun = u_sunDiff.rgb / max(sunPeak, 1.0);
	// Sky light on the clouds: the dome above, a darker bounce below.
	// Twilight tints the dome orange-pink; the clouds take a paler share of it.
	vec3 dome = mix(horizon, zenith, 0.5);
	float domeLuma = dot(dome, vec3(0.2126, 0.7152, 0.0722));
	vec3 skyLight = mix(mix(dome, vec3(domeLuma, domeLuma, domeLuma), 0.45), greyDome, overcast) * 1.15;
	sky = addCirrus(sky, ray, sun, cloudSun, skyLight, day);
	if (ray.y < 0.04 || cover < 0.02) return sky;
	float start = max(0.0, (650.0 - u_cloudSky.y) / ray.y);
	float stop = min(12000.0, (1130.0 - u_cloudSky.y) / ray.y);
	// Sample the entire layer even at oblique angles. Capping the step
	// length truncates the volume near the horizon into a flat sheet.
	// Low sky quality: half the steps, base shapes, one sun sample.
	bool high = u_cloudParams.y > 0.5;
	float steps = high ? 48.0 : 24.0;
	float stepLength = (stop - start) / steps;
	float jitter = fract(52.9829189 * fract(dot(pixel, vec2(0.06711056, 0.00583715))));
	if (stepLength <= 0.0) return sky;
	vec3 cloud = vec3(0.0, 0.0, 0.0);
	float transmission = 1.0;
	// Denser than the shadow field: opaque bodies with crisp edges, so the
	// erosion and the sunlit/shaded sides read.
	float extinction = 0.02 * (1.0 + 1.5 * overcast);
	float mu = dot(ray, sun);
	// Two lobes: a bright forward lobe (silver lining toward the sun) and a
	// soft back lobe.
	float phase = min(mix(cloudPhase(mu, 0.45), cloudPhase(mu, -0.2), 0.35), 3.0);
	for (int i = 0; i < 48; ++i) {
		if (float(i) >= steps) break;
		vec3 p = u_cloudSky.xyz + ray * (start + (float(i) + jitter) * stepLength);
		float density = high ? cloudDetailDensity(p, u_cloudWind.xy, cover) : cloudDensity(p);
		if (density > 0.002) {
			float alpha = 1.0 - exp(-density * stepLength * extinction);
			// Optical depth toward the sun: two samples of the base field.
			float toSun = high
			    ? cloudDensity(p + sun * 60.0) * 140.0 + cloudDensity(p + sun * 260.0) * 300.0
			    : cloudDensity(p + sun * 150.0) * 440.0;
			// Softer toward the sun: light leaks around the denser cores.
			float od = toSun * extinction * 0.5;
			// Multiple scattering: weaker, wider, less attenuated octaves.
			float energy = exp(-od) * phase + 0.5 * exp(-od * 0.25) * mix(1.0, phase, 0.4) +
			               0.3 * exp(-od * 0.08);
			// Powder: thin edges facing the sun stay darker than the body.
			float powder = 1.0 - exp(-density * 6.0);
			energy *= mix(1.0, powder, 0.5 * (1.0 - saturate(mu)) + 0.25);
			float h = saturate((p.y - 650.0) / 480.0);
			vec3 ambient = skyLight * mix(0.6, 1.0, h);
			vec3 light = ambient * 0.7 + cloudSun * min(energy, 3.0) * 0.55;
			cloud += light * alpha * transmission;
			transmission *= 1.0 - alpha;
			if (transmission < 0.015) break;
		}
	}
	return mix(sky, cloud + sky * transmission, smoothstep(0.08, 0.24, ray.y));
}

// The sky with the weather's height fog over it (fog.sh, #612).
vec3 renderSky(vec3 ray, vec2 pixel)
{
	return applySkyFogShafts(renderSkyClouds(ray, pixel), ray, pixel);
}

void main()
{
#ifdef PROP_ARRAY
	// Rows of the section's material (bgfx_prop_arrays.cpp, kPropMaterialRows).
	int material = int(v_material + 0.5);
	vec4 alphaTest = texelFetch(s_propMaterials, ivec2(0, material), 0);
	vec4 channels = texelFetch(s_propMaterials, ivec2(1, material), 0);
	vec4 baseUv = texelFetch(s_propMaterials, ivec2(2, material), 0);
	vec4 mixUv = texelFetch(s_propMaterials, ivec2(3, material), 0);
	vec4 matColor = texelFetch(s_propMaterials, ivec2(4, material), 0);
	vec4 layers = texelFetch(s_propMaterials, ivec2(5, material), 0);
	float baseChannel = channels.y;
	float mixChannel = channels.w;
#define SAMPLE_BASE(uv) texture2DArray(s_texColor, vec3(uv, layers.x))
#define SAMPLE_MIX(uv) texture2DArray(s_meshMix, vec3(uv, layers.y))
#else
	vec4 alphaTest = u_alphaTest;
	float baseChannel = u_lightmap.y;
	float mixChannel = u_lightmap.w;
	vec4 baseUv = u_meshBaseUv;
	vec4 mixUv = u_meshMixUv;
	vec4 matColor = u_color;
#define SAMPLE_BASE(uv) texture2D(s_texColor, uv)
#define SAMPLE_MIX(uv) texture2D(s_meshMix, uv)
#endif
	// A negative tint alpha is a traffic car fading in (#620): -alpha of it is
	// drawn, dithered; it is otherwise opaque.
	if (matColor.a < 0.0) {
		if (fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) >= -matColor.a)
			discard;
		matColor.a = 1.0;
	}
	if (u_cloudSky.w > 0.5) {
		gl_FragColor = vec4(renderSky(normalize(v_worldPos - u_cloudSky.xyz), gl_FragCoord.xy), 1.0);
		return;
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
	// Geometric facing, before any discard keeps the derivatives defined.
	vec3 face = cross(dFdx(v_worldPos), dFdy(v_worldPos));
	bool twoSided = alphaTest.z > 3.5;
	float coverage = twoSided ? alphaTest.z - 4.0 : alphaTest.z;
	vec3 n = normalize(v_normal);
	float ndl = max(abs(dot(n, normalize(vec3(0.35, 0.85, 0.45)))), 0.22);
	vec4 tex = SAMPLE_BASE( mapUv(uvSet(baseChannel, v_texcoord0, v_texcoord1, v_texcoord2), baseUv));
	if (mixChannel > 0.5) {
		vec4 layer = SAMPLE_MIX( mapUv(uvSet(mixChannel - 1.0, v_texcoord0, v_texcoord1, v_texcoord2), mixUv));
		tex.rgb = mix(tex.rgb, layer.rgb, layer.a);
	}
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
	}
	vec3 tint = matColor.rgb;
	// The instanced prop path carries the placement colour here (1 elsewhere).
	vec3 placement = v_tint.rgb;
	if (alphaTest.w < -2.5) {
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
	} else if (alphaTest.w > 1.5) {
		// ColorMixTex over white diffuse, in premultiplied alpha space.
		tex.rgb = mix(vec3(tex.a, tex.a, tex.a), tex.rgb, tex.a);
	} else if (alphaTest.w > 0.5) {
		tint = mix(matColor.rgb, vec3(1.0, 1.0, 1.0), tex.a);
	}
	// Stock maps store the sun and the shadows in a second texture. The
	// exe multiplies the diffuse by it and does not add a dynamic light.
	vec2 raw = uvSet(u_lightmap.z, v_texcoord0, v_texcoord1, v_texcoord2);
	vec2 luv = vec2(((raw.x - 0.5) - u_lightmapUv.z) * u_lightmapUv.x + 0.5,
	                0.5 - ((0.5 - raw.y) - u_lightmapUv.w) * u_lightmapUv.y);
	vec3 bake = texture2D(s_lightmap, luv).rgb;
	float use = step(0.5, u_lightmap.x);
	light = mix(light, 1.0, use);
	bake = mix(vec3(1.0, 1.0, 1.0), bake, use);
	float visibility = use < 0.5 ? sceneShadowVisibility(v_staticShadow, v_worldPos) : 1.0;
	float carVisibility = 1.0;
	float smokeTransmit = smokeShadowTransmit(v_worldPos);
	if (u_carDepthParams.x > 0.5) {
		vec3 p = mul(u_carDepthMtx, vec4(v_worldPos, 1.0)).xyz;
		float edge = min(min(p.x, 1.0 - p.x), min(p.y, 1.0 - p.y));
		if (edge > u_carDepthParams.y && p.z > 0.0 && p.z < 1.0) {
			vec2 offset = vec2(u_carDepthParams.y, 0.0);
			float depth = p.z - u_carDepthParams.z;
			float samples = shadow2D(s_carDepth, vec3(p.xy + offset.xy, depth))
			              + shadow2D(s_carDepth, vec3(p.xy - offset.xy, depth))
			              + shadow2D(s_carDepth, vec3(p.xy + offset.yx, depth))
			              + shadow2D(s_carDepth, vec3(p.xy - offset.yx, depth));
			carVisibility -= (1.0 - samples * 0.25) * smoothstep(0.005, 0.06, edge);
		}
	}
	float sunVisibility = u_staticShadowParams.w > 0.5 ? 1.0 : visibility;
	float localVisibility = u_staticShadowParams.w > 0.5 ? visibility : 1.0;
	// Cloud shadows (#612): the sky's clouds between this point and the sun.
	float cloudTransmit = u_sunDir.w > 0.5 ? cloudShadow(v_worldPos, normalize(u_sunDir.xyz)) : 1.0;
	vec3 illumination = vec3(light, light, light) * sunVisibility * cloudTransmit *
	                    mix(0.55, 1.0, carVisibility) * mix(0.55, 1.0, smokeTransmit);
	if (u_sunDir.w < -0.5) illumination = u_sunAmb.rgb*ambientVisibility(gl_FragCoord.xy);
	else if (u_sunDir.w > 0.5 && use < 0.5) {
		vec3 sun = normalize(u_sunDir.xyz);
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
		float direct = max(dot(sunNormal, sun), 0.0);
		illumination = u_sunAmb.rgb*ambientVisibility(gl_FragCoord.xy) + u_sunDiff.rgb * direct * min(sunVisibility, carVisibility) * smokeTransmit * cloudTransmit;
	}
	if (u_localLight.w > 0.0) {
		vec3 delta = u_localLight.xyz - v_worldPos;
		float d2 = dot(delta, delta);
		float facing = max(dot(n, delta * inversesqrt(max(d2, 0.001))), 0.0);
		illumination += localLightRadiance(delta,u_localLight.w,u_sunDir.w < -0.5)*facing*localVisibility;
	}
    vec3 fixtureDiffuse,fixtureHighlight;
    fixtureLighting(n,vec3(0.0,1.0,0.0),v_worldPos,1.0,false,fixtureDiffuse,fixtureHighlight);
    illumination+=fixtureDiffuse;
    // Cutout cards (grass, bushes, leaves) have normals that face a side of
    // the card, not the plant: a headlight at bumper height lit them like a
    // wall while the ground beside them stayed grazing-dark. Lamps light them
    // as the ground they stand on.
    bool cutoutCard=alphaTest.x>0.5 || alphaTest.x<0.0;
    illumination+=lampLighting(cutoutCard?vec3(0.0,1.0,0.0):n,v_worldPos);
	illumination += interiorSunDiffuse(n,v_worldPos);
	vec3 shaded = tex.rgb * bake * tint * placement * illumination;
	if (alphaTest.y > 1.5) {
		// EmissionMaskMap (SCX 0x06000005) selects lit windows/sign detail.
		vec2 emissionUv = mapUv(uvSet(u_lightmap.z, v_texcoord0, v_texcoord1, v_texcoord2), u_lightmapUv);
		vec3 emission = texture2D(s_lightmap, emissionUv).rgb;
		shaded = tex.rgb * tint * placement * emission;
	}
    if(alphaTest.w < -3.5) shaded *= interiorSunVisibility(u_cloudSky.xyz);
	// Emitters (#599): night facades (y = 2) and self-lit fixtures (y = 1.25)
	// carry their HDR gain in u_emissive, set right before each of their
	// draws; every other draw ignores it, whatever value it last held.
	if (alphaTest.y > 1.5 || abs(alphaTest.y - 1.25) < 0.05) shaded *= u_emissive.x;
	// The wall behind an additive overlay already carries the fog light.
	// Opaque vertex-colour walls share y = 1 with the OSD and flares.
	bool mixedWall = alphaTest.w < -0.5 && alphaTest.w > -2.5 && coverage < 0.5;
	if (alphaTest.y > 1.5)
		shaded *= fogTransmission(v_worldPos);
	else if (alphaTest.y < 0.9 || alphaTest.y > 1.1 || mixedWall)
		shaded = applyFogShafts(shaded, v_worldPos, gl_FragCoord.xy);
	gl_FragColor = vec4(shaded, outA * matColor.a);
}
