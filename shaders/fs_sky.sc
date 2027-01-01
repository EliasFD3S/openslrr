$input v_worldPos

// A depth-tested background with no discard. The rasterizer can reject
// covered samples before any of the atmospheric scattering or cloud march.
#include <bgfx_shader.sh>
SAMPLER2DSHADOW(s_staticShadow, 3);
uniform vec4 u_staticShadowParams;
uniform mat4 u_shadowCascades[4];
uniform vec4 u_shadowOrigin;
uniform vec4 u_shadowRanges;
uniform vec4 u_sunDir;
uniform vec4 u_sunDiff;
uniform vec4 u_cloudSky;
uniform vec4 u_cloudWind;
uniform vec4 u_cloudParams;
#include "fog.sh"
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
	// If all remaining octaves at maximum would still leave clear sky,
	// the thin sheet cannot contribute to this ray.
	float threshold = mix(0.68, 0.38, amount);
	float n = cloudNoise(vec3(uv, 1.7)) * 0.5;
	if (n + 0.5 <= threshold) return sky;
	n += cloudNoise(vec3(uv * 2.1, 3.1)) * 0.25;
	if (n + 0.25 <= threshold) return sky;
	n += cloudNoise(vec3(uv * 4.3, 5.3)) * 0.15;
	if (n + 0.1 <= threshold) return sky;
	n += cloudNoise(vec3(uv * 9.7, 7.9)) * 0.1;
	float sheet = smoothstep(threshold, 0.85, n) * min(amount * 1.8, 1.0);
	sheet *= smoothstep(0.02, 0.2, ray.y);
	float mu = dot(ray, sun);
	vec3 lit = ambient * 1.1 + sunColour * (0.35 + 0.25 * cloudPhase(mu, 0.75)) * day;
	return mix(sky, lit, sheet * 0.65);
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
	if (sun.y < 0.22 && ray.y > 0.02 && overcast < 1.0) {
		vec2 sphere = vec2(atan2(ray.z, ray.x), asin(clamp(ray.y, -1.0, 1.0)));
		float stars = starField(sphere, vec2(210.0, 97.0), 61.0)
		            + starField(sphere, vec2(347.0, 151.0), 19.0);
		stars *= (1.0 - smoothstep(-0.04, 0.22, sun.y)) * smoothstep(0.02, 0.16, ray.y) * (1.0 - overcast);
		sky += vec3(0.73, 0.82, 1.0) * stars;
	}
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
	if (ray.y <= 0.08 || cover < 0.02) return sky;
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
	vec3 ray = normalize(v_worldPos);
	gl_FragColor = vec4(renderSky(ray, gl_FragCoord.xy), 1.0);
}
