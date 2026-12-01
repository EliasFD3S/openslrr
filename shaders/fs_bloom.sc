$input v_texcoord0

#include <bgfx_shader.sh>

// Bloom (#599) on the HDR scene target (#598). A progressive mip chain:
//  pass 0: prefilter + first downsample. Soft threshold (knee) on the
//          brightest channel, and a Karis average over the four 2x2 groups so
//          a single overbright texel cannot flicker into a large glow.
//  pass 1: 13-tap downsample (Jimenez, "Next generation post processing in
//          Call of Duty: Advanced Warfare", SIGGRAPH 2014).
//  pass 2: 3x3 tent upsample, added onto the next larger mip by the blend
//          state (ONE, ONE).
uniform vec4 u_bloomParams; // x: pass, y: threshold, z: knee, w: tent radius (source texels)
uniform vec4 u_bloomTexel;  // xy: source texel size

SAMPLER2D(s_bloomInput, 0);

vec3 tap(vec2 uv)
{
	return texture2DLod(s_bloomInput, uv, 0.0).rgb;
}

float karisWeight(vec3 c)
{
	float luma = dot(c, vec3(0.2126, 0.7152, 0.0722));
	return 1.0 / (1.0 + luma);
}

vec3 prefilter(vec3 c)
{
	// Quadratic soft knee (as in Unity's bloom): below threshold - knee the
	// contribution is 0, above threshold + knee it is linear.
	float bright = max(c.r, max(c.g, c.b));
	float knee = max(u_bloomParams.z, 1e-4);
	float soft = clamp(bright - u_bloomParams.y + knee, 0.0, 2.0 * knee);
	soft = soft * soft / (4.0 * knee);
	float contribution = max(soft, bright - u_bloomParams.y) / max(bright, 1e-4);
	return c * contribution;
}

void main()
{
	vec2 uv = v_texcoord0;
	vec2 t = u_bloomTexel.xy;
	vec3 result;
	if (u_bloomParams.x > 1.5) {
		vec2 r = t * u_bloomParams.w;
		result = tap(uv) * 4.0
		       + (tap(uv + vec2(-r.x, 0.0)) + tap(uv + vec2(r.x, 0.0))
		        + tap(uv + vec2(0.0, -r.y)) + tap(uv + vec2(0.0, r.y))) * 2.0
		       + tap(uv + vec2(-r.x, -r.y)) + tap(uv + vec2(r.x, -r.y))
		       + tap(uv + vec2(-r.x, r.y)) + tap(uv + vec2(r.x, r.y));
		result *= 1.0 / 16.0;
	} else {
		vec3 a = tap(uv + t * vec2(-2.0, -2.0));
		vec3 b = tap(uv + t * vec2( 0.0, -2.0));
		vec3 c = tap(uv + t * vec2( 2.0, -2.0));
		vec3 d = tap(uv + t * vec2(-2.0,  0.0));
		vec3 e = tap(uv);
		vec3 f = tap(uv + t * vec2( 2.0,  0.0));
		vec3 g = tap(uv + t * vec2(-2.0,  2.0));
		vec3 h = tap(uv + t * vec2( 0.0,  2.0));
		vec3 i = tap(uv + t * vec2( 2.0,  2.0));
		vec3 j = tap(uv + t * vec2(-1.0, -1.0));
		vec3 k = tap(uv + t * vec2( 1.0, -1.0));
		vec3 l = tap(uv + t * vec2(-1.0,  1.0));
		vec3 m = tap(uv + t * vec2( 1.0,  1.0));
		if (u_bloomParams.x < 0.5) {
			// Five 2x2 groups, each prefiltered and Karis-weighted.
			vec3 g0 = prefilter((j + k + l + m) * 0.25);
			vec3 g1 = prefilter((a + b + d + e) * 0.25);
			vec3 g2 = prefilter((b + c + e + f) * 0.25);
			vec3 g3 = prefilter((d + e + g + h) * 0.25);
			vec3 g4 = prefilter((e + f + h + i) * 0.25);
			float w0 = karisWeight(g0) * 0.5, w1 = karisWeight(g1) * 0.125;
			float w2 = karisWeight(g2) * 0.125, w3 = karisWeight(g3) * 0.125;
			float w4 = karisWeight(g4) * 0.125;
			result = (g0 * w0 + g1 * w1 + g2 * w2 + g3 * w3 + g4 * w4) /
			         max(w0 + w1 + w2 + w3 + w4, 1e-4);
		} else {
			result = (j + k + l + m) * 0.125
			       + (a + c + g + i) * 0.03125
			       + (b + d + f + h) * 0.0625
			       + e * 0.125;
		}
	}
	gl_FragColor = vec4(max(result, vec3(0.0, 0.0, 0.0)), 1.0);
}
