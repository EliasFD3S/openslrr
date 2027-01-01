// The cloud field (#612), shared by the sky (fs_sky) and the cloud
// shadows on the world (fs_mesh) and on cars (fs_vehicle).
// A layer from 650 to 1130 m of value noise, moved by the wind offset; the
// cover lowers the threshold (0.45: the separated puffs of the pre-weather
// sky, 1: a closed layer).
uniform vec4 u_cloudShadow; // xy wind offset, z cover, w shadow strength (0 = off)

#include "cloud_hash.sh"
// The near shadow field is centred on the camera projected onto y=0.
// xy: centre in metres, zw: sun.xz / sun.y in render space.
uniform vec4 u_cloudField;
uniform vec4 u_cloudGrid; // xz origins in coarse cells (xy), fine cells (zw)
#ifdef VEHICLE_CLOUDS
SAMPLER2D(s_cloudGrid, 3);
#else
SAMPLER2D(s_cloudGrid, 6);
#endif

float cloudNoise(vec3 p)
{
	vec3 cell = floor(p);
	vec3 f = fract(p);
	f = f*f*(3.0 - 2.0*f);
	float a = mix(cloudHash(cell), cloudHash(cell + vec3(1.0, 0.0, 0.0)), f.x);
	float b = mix(cloudHash(cell + vec3(0.0, 1.0, 0.0)), cloudHash(cell + vec3(1.0, 1.0, 0.0)), f.x);
	float c = mix(cloudHash(cell + vec3(0.0, 0.0, 1.0)), cloudHash(cell + vec3(1.0, 0.0, 1.0)), f.x);
	float d = mix(cloudHash(cell + vec3(0.0, 1.0, 1.0)), cloudHash(cell + vec3(1.0, 1.0, 1.0)), f.x);
	return mix(mix(a, b, f.y), mix(c, d, f.y), f.z);
}

// The two base octaves always use Y cells 2..3 and 5..9 within
// the layer. Each texel caches four XZ corners at one integer height.
// Interpolate X, Y, Z as in cloudNoise so even the erosion threshold
// sees the same field. A low sun can project outside the cached area.
float cloudFieldNoise(vec3 p, vec2 origin)
{
    vec3 cell = floor(p);
    vec2 q = cell.xz - origin;
    if (any(lessThan(q, vec2(0.0, 0.0))) || any(greaterThan(q, vec2(127.0, 127.0)))
        || cell.y < 2.0 || cell.y >= 10.0) return cloudNoise(p);
    ivec2 at = ivec2(q.x, q.y + (cell.y - 2.0) * 128.0);
    vec4 lo = texelFetch(s_cloudGrid, at, 0);
    vec4 hi = texelFetch(s_cloudGrid, at + ivec2(0, 128), 0);
    vec3 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    vec2 lower = mix(lo.xz, lo.yw, f.x);
    vec2 upper = mix(hi.xz, hi.yw, f.x);
    vec2 v = mix(lower, upper, f.y);
    return mix(v.x, v.y, f.z);
}

float cloudDensityAt(vec3 p, vec2 wind, float cover)
{
	// Light samples along the sun ray often leave the finite layer.
	if (p.y <= 650.0 || p.y >= 1130.0) return 0.0;
	vec3 samplePos = (p - vec3(wind.x, 0.0, wind.y)) * vec3(0.0019, 0.0032, 0.0019);
	float low = 0.86 - 0.75 * cover;
	float base = cloudFieldNoise(samplePos, u_cloudGrid.xy) * 0.72;
	// No value of the finer octave can raise this sample above the threshold.
	if (base + 0.28 <= low) return 0.0;
	float profile = sin(3.14159 * saturate((p.y - 650.0) / 480.0));
	// A saturated base also fixes the result, especially in overcast skies.
	if (base >= low + 0.2) return profile;
	float shape = base + cloudFieldNoise(samplePos * 2.7, u_cloudGrid.zw) * 0.28;
	return smoothstep(low, low + 0.2, shape) * profile;
}

// The sky's detailed clouds (#612, Pure-like step): the same base field (so
// the ground shadows still match), shaped like cumulus (flat base, rounded
// top) and eroded by finer noise that drifts a little faster than the base,
// so the edges are wispy, the tops billow and the clouds slowly evolve.
float cloudDetailDensity(vec3 p, vec2 wind, float cover)
{
	float h = saturate((p.y - 650.0) / 480.0);
	// Wider bases, rounded tops; heavy cover fills the whole layer.
	float profile = smoothstep(0.0, 0.1, h) * (1.0 - smoothstep(mix(0.45, 0.85, cover), 1.0, h));
	if (profile <= 0.001) return 0.0;
	vec3 samplePos = (p - vec3(wind.x, 0.0, wind.y)) * vec3(0.0019, 0.0032, 0.0019);
	float low = 0.86 - 0.75 * cover;
	float base = cloudFieldNoise(samplePos, u_cloudGrid.xy) * 0.72;
	if (base + 0.28 <= low) return 0.0;
	float coverage = profile;
	if (base < low + 0.15) {
		float shape = base + cloudFieldNoise(samplePos * 2.7, u_cloudGrid.zw) * 0.28;
		coverage *= saturate((shape - low) / 0.15);
	}
	// Erosion is in [0, 0.7]. At full coverage the numerator equals
	// the denominator. At partial coverage, stop when even the smallest
	// possible erosion will eat through the remaining cloud.
	if (coverage >= 1.0) return 1.0;
	float t = saturate(h * 2.0);
	if (coverage <= max(0.001, 0.7 * min(t, 1.0 - t))) return 0.0;
	vec3 detailPos = (p - vec3(wind.x * 1.3, -wind.x * 0.05, wind.y * 1.3)) * 0.012;
	float detail = cloudNoise(detailPos) * 0.5;
	float lower = t < 0.5 ? detail + 0.5 : detail;
	if (coverage <= 0.7 * mix(1.0 - lower, lower, t)) return 0.0;
	detail += cloudNoise(detailPos * 2.3) * 0.3;
	lower = t < 0.5 ? detail + 0.2 : detail;
	if (coverage <= 0.7 * mix(1.0 - lower, lower, t)) return 0.0;
	detail += cloudNoise(detailPos * 5.1) * 0.2;
	// Wisps below, billows above.
	detail = mix(1.0 - detail, detail, t);
	float erosion = 0.7 * detail;
	return saturate((coverage - erosion) / max(1.0 - erosion, 0.05));
}

// Share of the sun reaching `world` through the cloud layer: three samples
// along the sun ray, the sky's extinction. The weather fades the strength out
// as the sky closes (overcast dims the sun evenly instead).
float cloudShadow(vec3 world, vec3 sun)
{
	if (u_cloudShadow.w <= 0.0 || sun.y < 0.05) return 1.0;
	float start = max(0.0, (650.0 - world.y) / sun.y);
	float stop = max(start, (1130.0 - world.y) / sun.y);
	float stepLength = (stop - start) / 3.0;
	float depth = 0.0;
	for (int i = 0; i < 3; ++i) {
		vec3 p = world + sun * (start + (float(i) + 0.5) * stepLength);
		depth += cloudDensityAt(p, u_cloudShadow.xy, u_cloudShadow.z);
		// -log(0.33), rounded up. No further sample can brighten it.
		if (depth * stepLength * 0.006 >= 1.109) break;
	}
	// Clouds scatter some light down: a full shadow keeps a third of the sun.
	float transmit = max(exp(-depth * stepLength * 0.006), 0.33);
	return mix(1.0, transmit, u_cloudShadow.w);
}
