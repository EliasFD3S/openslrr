// Distance and weather fog (#612), shared by fs_mesh, fs_vehicle and
// fs_particle. Three parts:
// - a bounded clear-air depth at daylight for outdoor geometry,
// - the aerial fade of the driving camera (Camera.setFog's near/far), as
//   before;
// - an exponential height fog from the weather: density u_fogRange.z (1/m)
//   at the base height u_fogEye.w, falling off with height at u_fogRange.w
//   (1/m), integrated in closed form along the view ray.
// The fog colour gains the sun's light scattered forward (Henyey-Greenstein,
// g = u_fogSun.w), so fog glows toward the sun.
uniform vec4 u_fogColor;   // rgb fog colour, a = 0 off or 1 + daylight air depth
uniform vec4 u_fogRange;   // x near, y far (aerial), z base density, w height falloff
uniform vec4 u_fogEye;     // xyz eye; w base height
uniform vec4 u_fogSun;     // rgb sun light scattered by the fog; w phase g
uniform vec4 u_fogSunDir;  // xyz toward the sun (world space); w light shafts on

float fogHeightDepth(vec3 eye, vec3 delta, float len)
{
	float k = max(u_fogRange.w, 1e-5);
	float base = exp(-clamp((eye.y - u_fogEye.w) * k, -20.0, 20.0));
	float x = clamp(delta.y * k, -20.0, 20.0);
	float shape = abs(x) > 1e-3 ? (1.0 - exp(-x)) / x : 1.0 - 0.5 * x;
	return u_fogRange.z * len * base * shape;
}

// `lit`: sunlit share of the ray (fog_shafts.sh); 1 without shafts.
vec3 fogInscatter(vec3 view, float lit)
{
	float g = u_fogSun.w;
	float mu = dot(view, u_fogSunDir.xyz);
	float phase = (1.0 - g * g) / pow(max(1.0 + g * g - 2.0 * g * mu, 1e-4), 1.5);
	return u_fogColor.rgb + u_fogSun.rgb * phase * lit;
}

float fogTransmissionAt(float len, float opticalDepth)
{
	float span = max(u_fogRange.y - u_fogRange.x, 1.0);
	float aerial = saturate((len - u_fogRange.x) / span);
	aerial = aerial * aerial * (3.0 - 2.0 * aerial);
	// Subtle clear-air perspective on city streets. The finite layer
	// approaches its limit in the distance, without changing the sky,
	// the camera's fade range or the density used for shafts.
	opticalDepth += max(u_fogColor.a - 1.0, 0.0) * len / (len + 160.0);
	return exp(-min(opticalDepth, 30.0)) * (1.0 - aerial);
}

// Additive light passes through the fog over an already fogged surface.
float fogTransmission(vec3 world)
{
	if (u_fogColor.a < 0.5) return 1.0;
	vec3 delta = world - u_fogEye.xyz;
	float len = length(delta);
	return fogTransmissionAt(len, fogHeightDepth(u_fogEye.xyz, delta, len));
}

vec3 applyFog(vec3 colour, vec3 world)
{
	if (u_fogColor.a < 0.5) return colour;
	vec3 delta = world - u_fogEye.xyz;
	float len = length(delta);
	float transmit = fogTransmissionAt(len, fogHeightDepth(u_fogEye.xyz, delta, len));
	return mix(fogInscatter(delta / max(len, 1e-3), 1.0), colour, transmit);
}

// The sky: only the height fog, along a long ray (the aerial fade would grey
// the whole dome).
vec3 applySkyFogLit(vec3 colour, vec3 ray, float lit)
{
	if (u_fogColor.a < 0.5 || u_fogRange.z <= 0.0) return colour;
	float len = 20000.0;
	float transmit = exp(-min(fogHeightDepth(u_fogEye.xyz, ray * len, len), 30.0));
	return mix(fogInscatter(ray, lit), colour, transmit);
}

vec3 applySkyFog(vec3 colour, vec3 ray)
{
	return applySkyFogLit(colour, ray, 1.0);
}
