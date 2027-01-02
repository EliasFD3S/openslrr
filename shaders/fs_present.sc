$input v_texcoord0

#include <bgfx_shader.sh>

// Present pass (#598): copies the RGBA16F scene target to the window before
// the OSD. Ported from LootDelivery/OpenSLR (openslrr/shaders/fs_present.sc,
// MIT), which tonemaps its linear scene with exposure and ACES.
// This renderer still lights in gamma space. The default tonemap is GT7
// (#600, below); the shoulder keeps the image of the direct backbuffer path
// below its knee and only rolls off HDR values above 1.
// x: exposure, y: tonemap (0 none, 1 ACES, 2 shoulder, 3 GT7, #600), z: bloom
// intensity (#599, 0 = none), w: shoulder knee.
uniform vec4 u_presentParams;
uniform vec4 u_presentEdge; // xy: scene texel size, z: maximum 2x MSAA correction
// Grading after the tonemap (#600), the parameters an Assetto Corsa ppfilter
// exposes: x gamma (output = c^(1/gamma)), y saturation, z contrast around
// 0.5, w vignette strength. Neutral: 1, 1, 1, 0.
uniform vec4 u_gradeParams;

SAMPLER2D(s_sceneColor, 0);
SAMPLER2D(s_bloom, 1);
// Auto exposure (#605): the adapted log2 average linear luminance (1x1).
// u_exposureParams: x on, y log2 of the target average, z min, w max (linear).
SAMPLER2D(s_exposure, 2);
uniform vec4 u_exposureParams;

// GT7 tone mapping (#600). Port of Polyphony Digital's sample operator
// (SIGGRAPH 2025 PBS course, "Driving Toward Reality: Physically Based Tone
// Mapping and Perceptual Fidelity in Gran Turismo 7", gt7_tone_mapping.cpp,
// MIT, Copyright (c) 2025 Polyphony Digital Inc.), via the HLSL port
// github.com/aletschfirn/gt7tonemapper. SDR path only: the curve targets the
// GT SDR paper white (250 cd/m2, 2.5 with 1.0 = 100 cd/m2) and the result is
// scaled back by 1 / 2.5. ICtCp is the uniform colour space.
// u_gt7Params: x blend ratio (0.6), y chroma fade start (0.98), z fade end
// (1.16), w input scale (2.5: this scene's white is the SDR paper white).
uniform vec4 u_gt7Params;

float gt7Curve(float x)
{
	const float peak = 2.5;       // 250 cd/m2
	const float alpha = 0.25;
	const float midPoint = 0.538;
	const float linearSection = 0.444;
	const float toeStrength = 1.280;
	if (x < 0.0) return 0.0;
	float k = (linearSection - 1.0) / (alpha - 1.0);
	float kA = peak * linearSection + peak * k;
	float kB = -peak * k * exp(linearSection / k);
	float kC = -1.0 / (k * peak);
	float weightLinear = smoothstep(0.0, midPoint, x);
	float weightToe = 1.0 - weightLinear;
	if (x < linearSection * peak) {
		float toeMapped = midPoint * pow(max(x / midPoint, 0.0), toeStrength);
		return weightToe * toeMapped + weightLinear * x;
	}
	return kA + kB * exp(x * kC);
}

// SMPTE ST 2084 (PQ); frame-buffer values with 1.0 = 100 cd/m2.
float pqEncode(float v)
{
	float y = max(v, 0.0) * 100.0 / 10000.0;
	float ym = pow(y, 0.1593017578125);
	return exp2(78.84375 * (log2(0.8359375 + 18.8515625 * ym) - log2(1.0 + 18.6875 * ym)));
}

float pqDecode(float n)
{
	float np = pow(clamp(n, 0.0, 1.0), 1.0 / 78.84375);
	float l = max(np - 0.8359375, 0.0) / (18.8515625 - 18.6875 * np);
	return pow(max(l, 0.0), 1.0 / 0.1593017578125) * 10000.0 / 100.0;
}

vec3 rgbToICtCp(vec3 c) // linear Rec.2020
{
	float l = pqEncode((c.r * 1688.0 + c.g * 2146.0 + c.b * 262.0) / 4096.0);
	float m = pqEncode((c.r * 683.0 + c.g * 2951.0 + c.b * 462.0) / 4096.0);
	float s = pqEncode((c.r * 99.0 + c.g * 309.0 + c.b * 3688.0) / 4096.0);
	return vec3((2048.0 * l + 2048.0 * m) / 4096.0,
	            (6610.0 * l - 13613.0 * m + 7003.0 * s) / 4096.0,
	            (17933.0 * l - 17390.0 * m - 543.0 * s) / 4096.0);
}

vec3 iCtCpToRgb(vec3 i) // linear Rec.2020
{
	float l = pqDecode(i.x + 0.00860904 * i.y + 0.11103 * i.z);
	float m = pqDecode(i.x - 0.00860904 * i.y - 0.11103 * i.z);
	float s = pqDecode(i.x + 0.560031 * i.y - 0.320627 * i.z);
	return max(vec3(3.43661 * l - 2.50645 * m + 0.0698454 * s,
	                -0.79133 * l + 1.9836 * m - 0.192271 * s,
	                -0.0259499 * l - 0.0989137 * m + 1.12486 * s), vec3_splat(0.0));
}

vec3 gt7ToneMap(vec3 rgb2020)
{
	const float peak = 2.5;
	vec3 ucs = rgbToICtCp(rgb2020);
	vec3 skewed = vec3(gt7Curve(rgb2020.r), gt7Curve(rgb2020.g), gt7Curve(rgb2020.b));
	vec3 skewedUcs = rgbToICtCp(skewed);
	float targetI = pqEncode(peak); // I of a grey at the target luminance
	float chromaScale = 1.0 - smoothstep(u_gt7Params.y, u_gt7Params.z, ucs.x / targetI);
	// The tone-mapped intensity with the original chroma, faded near the
	// target (Polyphony's gt7_tone_mapping.cpp; the HLSL port kept ucs.x).
	vec3 scaled = iCtCpToRgb(vec3(skewedUcs.x, ucs.yz * chromaScale));
	vec3 blended = mix(skewed, scaled, u_gt7Params.x);
	return min(blended, vec3_splat(peak)) / peak;
}

// This scene is gamma-encoded sRGB: decode with 2.2, so the round trip is
// exact, and move between Rec.709 and Rec.2020 primaries.
vec3 gt7Present(vec3 c)
{
	vec3 lin = pow(max(c, vec3_splat(0.0)), vec3_splat(2.2)) * u_gt7Params.w;
	vec3 r2020 = vec3(dot(lin, vec3(0.627404, 0.329283, 0.043313)),
	                  dot(lin, vec3(0.069097, 0.919540, 0.011362)),
	                  dot(lin, vec3(0.016391, 0.088013, 0.895595)));
	vec3 mapped = gt7ToneMap(r2020);
	vec3 r709 = vec3(dot(mapped, vec3(1.660491, -0.587641, -0.072850)),
	                 dot(mapped, vec3(-0.124550, 1.132900, -0.008349)),
	                 dot(mapped, vec3(-0.018151, -0.100579, 1.118730)));
	return pow(clamp(r709, 0.0, 1.0), vec3_splat(1.0 / 2.2));
}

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

// Both 2x MSAA samples can miss the same diagonal. Look for a stair step
// with two neighbours on the far side and two agreeing with this pixel.
// Require the far corner to agree too, to protect wires and resolved edges.
vec3 resolveDiagonal(vec2 uv, vec3 center)
{
	vec2 dx = vec2(u_presentEdge.x, 0.0);
	vec2 dy = vec2(0.0, u_presentEdge.y);
	vec3 l = texture2DLod(s_sceneColor, uv - dx, 0.0).rgb;
	vec3 r = texture2DLod(s_sceneColor, uv + dx, 0.0).rgb;
	vec3 t = texture2DLod(s_sceneColor, uv - dy, 0.0).rgb;
	vec3 b = texture2DLod(s_sceneColor, uv + dy, 0.0).rgb;
	const vec3 weights = vec3(0.2126, 0.7152, 0.0722);
	float y = dot(center, weights);
	vec4 d = vec4(dot(l, weights), dot(r, weights), dot(t, weights), dot(b, weights)) - y;
	bool left = abs(d.x) > abs(d.y);
	bool top = abs(d.z) > abs(d.w);
	float a = left ? d.x : d.y;
	float c = top ? d.z : d.w;
	float lo = min(abs(a), abs(c)), hi = max(abs(a), abs(c));
	float nearDelta = max(min(abs(d.x), abs(d.y)), min(abs(d.z), abs(d.w)));
	if (a * c <= 0.0 || lo <= max(0.075, 0.5 * hi) || nearDelta >= 0.28 * hi)
		return center;

	vec2 corner = uv + (left ? -dx : dx) + (top ? -dy : dy);
	vec3 q = texture2DLod(s_sceneColor, corner, 0.0).rgb;
	float error = abs(dot(q, weights) - y - (abs(a) > abs(c) ? a : c));
	float blend = smoothstep(0.075, 0.14, lo) * smoothstep(0.5 * hi, 0.8 * hi, lo)
	            * (1.0 - smoothstep(0.10 * hi, 0.28 * hi, nearDelta))
	            * (1.0 - smoothstep(0.12 * hi, 0.40 * hi, error));
	// Leave bright signs, lenses and other HDR peaks intact.
	vec3 peak = max(max(center, q), max(max(l, r), max(t, b)));
	blend *= 1.0 - smoothstep(0.85, 0.98, max(peak.r, max(peak.g, peak.b)));
	vec3 across = ((left ? l : r) + (top ? t : b)) * 0.5;
	return mix(center, across, blend * u_presentEdge.z);
}

void main()
{
	vec3 color = texture2D(s_sceneColor, v_texcoord0).rgb;
	if (u_presentEdge.z > 0.0)
		color = resolveDiagonal(v_texcoord0, color);
	// The half-resolution end of the bloom chain, filtered bilinearly.
	if (u_presentParams.z > 0.0)
		color += texture2DLod(s_bloom, v_texcoord0, 0.0).rgb * u_presentParams.z;
	color *= u_presentParams.x;
	if (u_exposureParams.x > 0.5) {
		float average = texture2DLod(s_exposure, vec2(0.5, 0.5), 0.0).r;
		float linearGain = clamp(exp2(u_exposureParams.y - average), u_exposureParams.z, u_exposureParams.w);
		// The scene is gamma-encoded: a linear gain k is k^(1/2.2) here.
		color *= pow(max(linearGain, 1e-4), 1.0 / 2.2);
	}
	if (u_presentParams.y > 2.5) color = gt7Present(color);
	else if (u_presentParams.y > 1.5) color = shoulder(color, u_presentParams.w);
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
