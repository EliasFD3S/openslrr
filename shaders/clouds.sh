// The cloud field (#612), shared by the sky (fs_mesh renderSky) and the cloud
// shadows on the world (fs_mesh) and on cars (fs_vehicle).
// A layer from 650 to 1130 m of value noise, moved by the wind offset; the
// cover lowers the threshold (0.45: the separated puffs of the pre-weather
// sky, 1: a closed layer).
uniform vec4 u_cloudShadow; // xy wind offset, z cover, w shadow strength (0 = off)

float cloudHash(vec3 p)
{
	return fract(sin(dot(p, vec3(127.1, 311.7, 74.7))) * 43758.5453);
}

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

float cloudDensityAt(vec3 p, vec2 wind, float cover)
{
	vec3 samplePos = (p - vec3(wind.x, 0.0, wind.y)) * vec3(0.0019, 0.0032, 0.0019);
	float shape = cloudNoise(samplePos) * 0.72 + cloudNoise(samplePos * 2.7) * 0.28;
	float low = 0.86 - 0.75 * cover;
	return smoothstep(low, low + 0.2, shape) * sin(3.14159 * saturate((p.y - 650.0) / 480.0));
}

// Share of the sun reaching `world` through the cloud layer: four samples
// along the sun ray, the sky's extinction. The weather fades the strength out
// as the sky closes (overcast dims the sun evenly instead).
float cloudShadow(vec3 world, vec3 sun)
{
	if (u_cloudShadow.w <= 0.0 || sun.y < 0.05) return 1.0;
	float start = max(0.0, (650.0 - world.y) / sun.y);
	float stop = max(start, (1130.0 - world.y) / sun.y);
	float stepLength = (stop - start) * 0.25;
	float depth = 0.0;
	for (int i = 0; i < 4; ++i) {
		vec3 p = world + sun * (start + (float(i) + 0.5) * stepLength);
		depth += cloudDensityAt(p, u_cloudShadow.xy, u_cloudShadow.z);
	}
	// Clouds scatter some light down: a full shadow keeps a third of the sun.
	float transmit = max(exp(-depth * stepLength * 0.006), 0.33);
	return mix(1.0, transmit, u_cloudShadow.w);
}
