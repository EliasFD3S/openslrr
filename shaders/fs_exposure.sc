$input v_texcoord0

#include <bgfx_shader.sh>

// Auto exposure (#605), all on the GPU (no readback):
//  pass 0: log2 of the linear luminance of the scene, 4x4 taps per texel of
//          a 64x64 grid, averaged;
//  pass 1: halves the grid (one bilinear tap at the centre of a 2x2 block);
//  pass 2: adapts towards the 1x1 average: mix(previous, current, rate).
// The present pass turns the adapted log luminance into an exposure.
uniform vec4 u_exposurePass; // x: pass, y: adaptation rate (0-1), zw: output texel size

SAMPLER2D(s_exposureInput, 0);
SAMPLER2D(s_exposurePrev, 1);

float logLuminance(vec2 uv)
{
	vec3 c = texture2DLod(s_exposureInput, uv, 0.0).rgb;
	// This scene is gamma-encoded: measure the linear light.
	vec3 lin = pow(max(c, vec3_splat(0.0)), vec3_splat(2.2));
	return log2(max(dot(lin, vec3(0.2126, 0.7152, 0.0722)), 1.0 / 4096.0));
}

void main()
{
	float value;
	if (u_exposurePass.x < 0.5) {
		value = 0.0;
		for (int y = 0; y < 4; ++y)
			for (int x = 0; x < 4; ++x) {
				vec2 offset = (vec2(float(x), float(y)) - vec2(1.5, 1.5)) * 0.25;
				value += logLuminance(v_texcoord0 + offset * u_exposurePass.zw);
			}
		value *= 1.0 / 16.0;
	} else if (u_exposurePass.x < 1.5) {
		value = texture2DLod(s_exposureInput, v_texcoord0, 0.0).r;
	} else {
		float current = texture2DLod(s_exposureInput, vec2(0.5, 0.5), 0.0).r;
		float previous = texture2DLod(s_exposurePrev, vec2(0.5, 0.5), 0.0).r;
		value = mix(previous, current, u_exposurePass.y);
	}
	gl_FragColor = vec4(value, 0.0, 0.0, 1.0);
}
