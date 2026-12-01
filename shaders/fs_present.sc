$input v_texcoord0

#include <bgfx_shader.sh>

// Present pass (#598): copies the RGBA16F scene target to the window before
// the OSD. Ported from LootDelivery/OpenSLR (openslrr/shaders/fs_present.sc,
// MIT), which tonemaps its linear scene with exposure and ACES.
// This renderer still lights in gamma space. The default tonemap is the
// shoulder below (#600): below its knee the image matches the direct
// backbuffer path; only HDR values above 1 (emitters, sun, bloom) roll off.
// x: exposure, y: tonemap (0 none, 1 ACES, 2 shoulder, #600), z: bloom
// intensity (#599, 0 = none), w: shoulder knee.
uniform vec4 u_presentParams;
// Grading after the tonemap (#600), the parameters an Assetto Corsa ppfilter
// exposes: x gamma (output = c^(1/gamma)), y saturation, z contrast around
// 0.5, w vignette strength. Neutral: 1, 1, 1, 0.
uniform vec4 u_gradeParams;

SAMPLER2D(s_sceneColor, 0);
SAMPLER2D(s_bloom, 1);

vec3 aces(vec3 x)
{
	// Narkowicz 2015 ACES approximation.
	const float a = 2.51;
	const float b = 0.03;
	const float c = 2.43;
	const float d = 0.59;
	const float e = 0.14;
	return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

// Shoulder (#600): identity up to the knee, then everything above rolls off
// smoothly towards 1 (C1 at the knee). It scales the colour by its brightest
// channel, so an overbright red sign stays red instead of clipping pale.
// The game's art was authored for a clamped gamma display, so content
// below the knee keeps its look; ACES shifted its contrast and colour.
vec3 shoulder(vec3 c, float knee)
{
	float peak = max(c.r, max(c.g, c.b));
	if (peak <= knee) return c;
	float range = max(1.0 - knee, 1e-4);
	float mapped = knee + range * (1.0 - exp(-(peak - knee) / range));
	return c * (mapped / peak);
}

void main()
{
	vec3 color = texture2D(s_sceneColor, v_texcoord0).rgb;
	// The half-resolution end of the bloom chain, filtered bilinearly.
	if (u_presentParams.z > 0.0)
		color += texture2DLod(s_bloom, v_texcoord0, 0.0).rgb * u_presentParams.z;
	color *= u_presentParams.x;
	if (u_presentParams.y > 1.5) color = shoulder(color, u_presentParams.w);
	else if (u_presentParams.y > 0.5) color = aces(color);
	color = clamp(color, 0.0, 1.0);
	color = (color - 0.5) * u_gradeParams.z + 0.5;
	float luma = dot(clamp(color, 0.0, 1.0), vec3(0.2126, 0.7152, 0.0722));
	color = mix(vec3(luma, luma, luma), color, u_gradeParams.y);
	color = pow(clamp(color, 0.0, 1.0), vec3_splat(1.0 / max(u_gradeParams.x, 0.1)));
	if (u_gradeParams.w > 0.0) {
		vec2 d = v_texcoord0 - vec2(0.5, 0.5);
		// 1 at the centre, 1 - 2*strength in the corners (d.d = 0.5).
		color *= 1.0 - u_gradeParams.w * 4.0 * dot(d, d);
	}
	// The window alpha is used by the desktop compositor: keep it opaque.
	gl_FragColor = vec4(color, 1.0);
}
