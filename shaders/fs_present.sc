$input v_texcoord0

#include <bgfx_shader.sh>

// Present pass (#598): copies the RGBA16F scene target to the window before
// the OSD. Ported from LootDelivery/OpenSLR (openslrr/shaders/fs_present.sc,
// MIT), which tonemaps its linear scene with exposure and ACES.
// This renderer still lights in gamma space, so the default is a plain copy
// (exposure 1, no tonemap) and the image matches the direct backbuffer path.
// x: exposure, y: 1 = ACES tonemap, z: bloom intensity (#599, 0 = none).
uniform vec4 u_presentParams;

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

void main()
{
	vec3 color = texture2D(s_sceneColor, v_texcoord0).rgb;
	// The half-resolution end of the bloom chain, filtered bilinearly.
	if (u_presentParams.z > 0.0)
		color += texture2DLod(s_bloom, v_texcoord0, 0.0).rgb * u_presentParams.z;
	color *= u_presentParams.x;
	if (u_presentParams.y > 0.5) color = aces(color);
	// The window alpha is used by the desktop compositor: keep it opaque.
	gl_FragColor = vec4(color, 1.0);
}
