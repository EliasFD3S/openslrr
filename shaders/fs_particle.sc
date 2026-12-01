$input v_texcoord0, v_texcoord1, v_texcoord2, v_color0, v_worldPos, v_viewPos, v_normal, v_tint

// Volumetric tyre smoke and ground dust (#454), drawn as camera-facing
// impostors of a sphere of smoke: per pixel the puff's thickness along the
// view ray, eroded by 3D fbm noise that boils with the particle's age, lit
// by the sun through itself (an optical depth toward the light) with
// Henyey-Greenstein forward scattering at the thin edges, plus the sky.
// The sun's light is shadowed per vertex (vs_particle.sc, v_tint.x); the
// lamps and headlights arrive summed per particle by the CPU (v_normal),
// already weighted by their forward scattering toward the camera. Soft
// against the scene's depth (the AO depth prepass) and against the ground
// plane of its emission. Output is premultiplied alpha.
//
// Modes (v_texcoord2.y): 0 smoke/dust, 1 debris (grass blades, pebbles:
// small lit sprites of the cloud texture), 2 skid mark (texture times the
// vertex colour, for a multiply-over-alpha blend), 3 smoke shadow map,
// 4 spark (emissive streak, additive), 5 exhaust flame ember (#528,
// additive), 6 exhaust flame jet and 7 its core seen end on (#528, additive,
// from the flame atlas), 8 debris from a sprite atlas (#568: grass
// clippings, stones, sand clumps, snow; v_texcoord1.y the tile, v_texcoord2.x
// the grid as cols + rows / 16).
#include <bgfx_shader.sh>

SAMPLER2D(s_texColor, 0);
SAMPLER2D(s_particleDepth, 1);

uniform vec4 u_particleSun;       // xyz toward the sun (render space), w: its strength
uniform vec4 u_particleSunColor;  // rgb: the sun's diffuse
uniform vec4 u_particleAmbient;   // rgb: the sky's ambient
uniform vec4 u_particleCam[4];    // right, up, forward (into the screen), eye
uniform vec4 u_particleParams;    // time, soft depth on, 1/width, 1/height
uniform vec4 u_particleDepth;     // projection A/B, homogeneous depth
uniform vec4 u_fogColor;
uniform vec4 u_fogRange;
uniform vec4 u_fogEye;

float hash3(vec3 p) {
	p = fract(p * 0.3183099 + vec3(0.11, 0.17, 0.13));
	p *= 17.0;
	return fract(p.x * p.y * p.z * (p.x + p.y + p.z));
}

float noise3(vec3 x) {
	vec3 i = floor(x);
	vec3 f = fract(x);
	f = f * f * (3.0 - 2.0 * f);
	float a = mix(hash3(i + vec3(0.0, 0.0, 0.0)), hash3(i + vec3(1.0, 0.0, 0.0)), f.x);
	float b = mix(hash3(i + vec3(0.0, 1.0, 0.0)), hash3(i + vec3(1.0, 1.0, 0.0)), f.x);
	float c = mix(hash3(i + vec3(0.0, 0.0, 1.0)), hash3(i + vec3(1.0, 0.0, 1.0)), f.x);
	float d = mix(hash3(i + vec3(0.0, 1.0, 1.0)), hash3(i + vec3(1.0, 1.0, 1.0)), f.x);
	return mix(mix(a, b, f.y), mix(c, d, f.y), f.z);
}

// Three octaves for the body, two for the detail: a camera inside a cloud
// shades every pixel through dozens of puffs, so octaves are the cost.
// Each is normalised to 0..1.
float fbm3(vec3 p) {
	float sum = 0.571 * noise3(p);
	p = p * 2.03 + vec3(1.7, 9.2, 3.1);
	sum += 0.286 * noise3(p);
	p = p * 2.03 + vec3(1.7, 9.2, 3.1);
	return sum + 0.143 * noise3(p);
}
float fbm2(vec3 p) {
	return 0.667 * noise3(p) + 0.333 * noise3(p * 2.03 + vec3(1.7, 9.2, 3.1));
}

float linearDepth(float d) {
	float ndc = u_particleDepth.z > 0.5 ? d * 2.0 - 1.0 : d;
	float divisor = ndc - u_particleDepth.x;
	return u_particleDepth.y / (abs(divisor) > 1e-8 ? divisor : -1e-8);
}

vec3 applyFog(vec3 colour, vec3 worldPos) {
	if (u_fogColor.a < 0.5) return colour;
	float span = max(u_fogRange.y - u_fogRange.x, 1.0);
	float t = saturate((length(worldPos - u_fogEye.xyz) - u_fogRange.x) / span);
	t = t * t * (3.0 - 2.0 * t);
	return mix(colour, u_fogColor.rgb, t);
}

void main() {
	float mode = v_texcoord2.y;
	if (mode > 7.5) {
		// Debris from a sprite atlas (#568): its tile, turned with the
		// particle (the quad is), lit by the sun and the sky like a small
		// object with a normal facing the camera and up.
		vec2 ca = v_texcoord0;
		float cols = floor(v_texcoord2.x);
		float rows = max(1.0, floor(fract(v_texcoord2.x) * 16.0 + 0.5));
		float tileA = floor(v_texcoord1.y);
		vec2 cell = vec2(mod(tileA, cols), floor(tileA / cols));
		vec2 uvA = (cell + vec2(ca.x * 0.5 + 0.5, 0.5 - ca.y * 0.5)) / vec2(cols, rows);
		vec4 texA = texture2D(s_texColor, uvA);
		float alphaA = texA.a * v_color0.a;
		if (alphaA < 0.02) discard;
		vec3 sunA = normalize(u_particleSun.xyz + vec3(0.0, 1e-4, 0.0));
		vec3 nA = normalize(-u_particleCam[2].xyz + vec3(0.0, 0.8, 0.0));
		vec3 lightA = u_particleAmbient.rgb + v_normal +
		              u_particleSunColor.rgb * u_particleSun.w * v_tint.x * (0.45 + 0.55 * saturate(dot(nA, sunA)));
		vec3 colourA = applyFog(texA.rgb * v_color0.rgb * lightA, v_worldPos);
		gl_FragColor = vec4(colourA * alphaA, alphaA);
		return;
	}
	if (mode > 6.5) {
		// A backfire's core seen down the pipe (#528): one of the atlas's two
		// fire tiles (5, 6), turning, coloured by its brightness.
		vec2 cc = v_texcoord0;
		float seedC = v_texcoord1.y;
		float ageC = v_texcoord2.x;
		float angle = seedC * 6.2831853 + ageC * 2.0;
		vec2 rc = vec2(cc.x * cos(angle) - cc.y * sin(angle), cc.x * sin(angle) + cc.y * cos(angle));
		if (dot(rc, rc) >= 1.0) discard;
		float tileC = seedC < 0.5 ? 1.0 : 2.0;
		vec2 uvC = vec2((tileC + rc.x * 0.5 + 0.5) * 0.25, (1.0 + rc.y * 0.5 + 0.5) * 0.5);
		float maskC = texture2D(s_texColor, uvC).r;
		vec3 fireC = mix(vec3(0.85, 0.18, 0.03), vec3(1.0, 0.55, 0.12), smoothstep(0.1, 0.5, maskC));
		fireC = mix(fireC, vec3(1.0, 0.9, 0.65), smoothstep(0.55, 0.95, maskC) * (1.0 - ageC));
		vec3 litC = fireC * maskC * v_color0.a * 2.0 * (1.0 - smoothstep(0.6, 1.0, ageC));
		gl_FragColor = vec4(vec3(1.0, 1.0, 1.0) - exp(-litC), 0.0);
		return;
	}
	if (mode > 5.5) {
		// A backfire jet (#528): a tongue of fire from the pipe (v_texcoord0.x
		// -1, its root) to its tip (+1), v_texcoord0.y across, drawn from
		// the flame atlas (particles.rpk backfire_flames, Kenney's Particle
		// Pack, CC0): the five muzzle tiles, base at 0.88 of the tile height.
		// Two tiles crossfade over its life so the fire boils; a little noise
		// streaming outward bends it. Coloured by brightness: red at the
		// edges, orange, a white-yellow core, blue at the root.
		vec2 cj = v_texcoord0;
		float xj = cj.x * 0.5 + 0.5;
		float seedJ = v_texcoord1.y;
		float ageJ = v_texcoord2.x;
		float tJ = u_particleParams.x;
		float bend = fbm2(vec3(xj * 2.5 - tJ * 10.0, cj.y, seedJ * 19.0)) - 0.5;
		float frame = seedJ * 5.0 + ageJ * 2.5;
		float fa = mod(floor(frame), 5.0);
		float fb = mod(fa + 1.0, 5.0);
		vec2 inTile = vec2(saturate(0.5 + cj.y * 0.5 + bend * 0.08 * xj), mix(0.88, 0.02, xj));
		vec2 uvA = vec2((mod(fa, 4.0) + inTile.x) * 0.25, (floor(fa / 4.0) + inTile.y) * 0.5);
		vec2 uvB = vec2((mod(fb, 4.0) + inTile.x) * 0.25, (floor(fb / 4.0) + inTile.y) * 0.5);
		float maskJ = mix(texture2D(s_texColor, uvA).r, texture2D(s_texColor, uvB).r, fract(frame));
		if (maskJ < 0.004) discard;
		float heat = maskJ * (1.0 - 0.5 * ageJ) * (1.1 - 0.4 * xj);
		vec3 fireJ = mix(vec3(0.85, 0.16, 0.03), vec3(1.0, 0.5, 0.1), smoothstep(0.12, 0.5, heat));
		fireJ = mix(fireJ, vec3(1.0, 0.9, 0.65), smoothstep(0.55, 0.95, heat));
		fireJ = mix(fireJ, vec3(0.45, 0.6, 1.0), (1.0 - smoothstep(0.0, 0.12, xj)) * 0.45 * maskJ);
		float fadeJ = 1.0 - smoothstep(0.6, 1.0, ageJ);
		vec3 litJ = fireJ * maskJ * fadeJ * v_color0.a * 2.2;
		gl_FragColor = vec4(vec3(1.0, 1.0, 1.0) - exp(-litJ), 0.0);
		return;
	}
	if (mode > 4.5) {
		// An exhaust flame (#528): a tongue of fire along its motion, its
		// edge torn by noise that boils fast, white-yellow at the core and
		// orange to red outside, added to the scene. v_texcoord0.x runs along
		// the flame (-1 its root, 1 its tip), v_texcoord2.x is its age (0..1).
		vec2 cf = v_texcoord0;
		float seedF = v_texcoord1.y;
		float ageF = v_texcoord2.x;
		vec3 qf = vec3(cf.x * 1.3 - u_particleParams.x * 9.0, cf.y * 2.2,
		               seedF * 31.0 + u_particleParams.x * 5.0);
		float nf = fbm2(qf * 1.7);
		// A teardrop: full width at the root, thinning to the tip.
		float across = cf.y / mix(1.0, 0.45, saturate(cf.x * 0.5 + 0.5));
		float df = cf.x * cf.x * 0.85 + across * across;
		float bodyF = smoothstep(0.0, 0.7, 1.0 - df - (nf - 0.5) * 0.6);
		if (bodyF < 0.002) discard;
		float coreF = bodyF * bodyF * (1.0 - ageF);
		vec3 fire = mix(v_color0.rgb, vec3(1.0, 0.92, 0.7), saturate(coreF * 1.2));
		vec3 litF = fire * bodyF * v_color0.a * 2.0;
		gl_FragColor = vec4(vec3(1.0, 1.0, 1.0) - exp(-litF), 0.0);
		return;
	}
	if (mode > 3.5) {
		// A spark: a glowing streak, its core white-hot, added to the scene.
		vec2 cp = v_texcoord0;
		float rp = dot(cp, cp);
		if (rp >= 1.0) discard;
		float glow = (1.0 - rp) * (1.0 - rp);
		vec3 hot = mix(v_color0.rgb, vec3(1.0, 0.95, 0.8), glow * glow * 0.6);
		gl_FragColor = vec4(hot * glow * v_color0.a * 2.5, 0.0);
		return;
	}
	if (mode > 2.5) {
		// Smoke shadow map (update_smoke_shadow): a sun-facing disc with
		// the puff's noise. rgb: transmittance (multiplied), a: the light
		// depth of its front (MIN), u_particleParams.y depth per metre.
		vec2 cs = v_texcoord0;
		float rs = dot(cs, cs);
		if (rs >= 1.0) discard;
		float zs = sqrt(1.0 - rs);
		float seedS = v_texcoord1.y;
		vec3 qs = vec3(cs * 1.2, zs) + vec3(seedS * 37.0, seedS * 11.0, seedS * 23.0) +
		          vec3(0.0, -u_particleParams.x * 0.22, 0.0);
		float bodyS = fbm2(qs * 1.6);
		float densityS = saturate(zs * 1.5 - (1.0 - bodyS) * 0.9) * (1.0 - smoothstep(0.35, 1.0, rs));
		float aS = densityS * v_color0.a;
		gl_FragColor = vec4(vec3(1.0 - aS * 0.2, 1.0 - aS * 0.2, 1.0 - aS * 0.2),
		                    gl_FragCoord.z - v_texcoord1.x * zs * u_particleParams.y);
		return;
	}
	if (mode > 1.5) {
		vec4 mark = texture2D(s_texColor, v_texcoord0);
		float a = mark.a * v_color0.a;
		gl_FragColor = vec4(mark.rgb * v_color0.rgb * a, a);
		return;
	}
	vec2 c = v_texcoord0;
	float r2 = dot(c, c);
	if (r2 >= 1.0) discard;
	vec3 right = u_particleCam[0].xyz;
	vec3 up = u_particleCam[1].xyz;
	vec3 forward = u_particleCam[2].xyz;
	float radius = max(v_texcoord1.x, 0.01);
	float seed = v_texcoord1.y;
	float z = sqrt(1.0 - r2);
	// The sphere's surface toward the camera.
	vec3 n = normalize(right * c.x + up * c.y - forward * z);
	vec3 sun = normalize(u_particleSun.xyz + vec3(0.0, 1e-4, 0.0));
	vec3 sunLight = u_particleSunColor.rgb * u_particleSun.w;
	float sunVisible = v_tint.x;
	vec3 lamps = v_normal;
	vec3 sky = u_particleAmbient.rgb;
	// Height of this pixel's front above the ground the particle came from.
	float groundHeight = v_texcoord2.x + n.y * radius;
	float alpha;
	vec3 colour;
	if (mode > 0.5) {
		vec4 tex = texture2D(s_texColor, c * 0.5 + 0.5);
		alpha = tex.a * v_color0.a;
		vec3 albedo = tex.rgb * v_color0.rgb;
		colour = albedo * (sky + sunLight * sunVisible * (0.35 + 0.65 * saturate(dot(n, sun))) + lamps);
	} else {
		float time = u_particleParams.x;
		// Noise in world space, at a point inside the puff: neighbouring puffs
		// read the same field, so a cloud of them is one irregular volume, not
		// a heap of balls. It drifts up and with a slow swirl over time; the
		// seed only nudges it so each puff still evolves a little.
		vec3 centre = v_worldPos - (right * c.x + up * c.y) * radius;
		vec3 inside = centre + n * (radius * 0.6);
		vec3 drift = vec3(time * 0.05, -time * 0.18, time * 0.04) + vec3(seed * 1.7, seed * 0.9, seed * 1.3);
		vec3 q = inside * 0.32 + drift;
		float body = fbm3(q) * 0.94;
		float detail = fbm2(inside * 1.15 + drift * 2.0 + vec3(5.2, 1.3, 7.7)) * 0.94;
		// The puff's outline is eaten by the same field: no round rim.
		float edge = 1.0 - smoothstep(0.35, 1.0, r2 + (0.55 - body) * 0.9 + (0.5 - detail) * 0.25);
		float shape = z * 1.2 - (1.0 - body) * 1.1 - (1.0 - detail) * 0.3 + 0.35;
		float density = saturate(shape) * edge;
		// The authored puff (the cfg's texture) still shapes the cloud.
		vec4 tex = texture2D(s_texColor, c * 0.5 + 0.5);
		density *= mix(1.0, tex.a, 0.3);
		// Thick smoke scatters light many times: lift a grey cfg colour toward
		// white so it reads as tyre smoke, not oil smoke; a coloured dust
		// (sand) keeps its colour.
		vec3 tinted = v_color0.rgb * mix(vec3(1.0, 1.0, 1.0), tex.rgb, 0.25);
		float hi = max(tinted.r, max(tinted.g, tinted.b));
		float saturation = (hi - min(tinted.r, min(tinted.g, tinted.b))) / max(hi, 1e-3);
		vec3 albedo = mix(tinted, vec3(0.93, 0.93, 0.93), 0.6 * (1.0 - saturate(saturation * 4.0)));

		// Light reaching this pixel crosses the puff from the sun side: an
		// optical depth growing from the lit face to the far face.
		// Lit as a cloud, not as balls: the puff's own normal bends toward the
		// sky so a cloud of puffs shades as one body.
		vec3 nl = normalize(mix(n, vec3(0.0, 1.0, 0.0), 0.55));
		float ndl = dot(nl, sun);
		float across = 1.0 - (ndl * 0.5 + 0.5);
		float shadow = exp(-0.9 * across * (0.3 + density * z));
		// Forward scattering: bright rims when looking toward the sun
		// through the thin edges (Henyey-Greenstein, g 0.6, isotropic = 1).
		vec3 view = normalize(v_worldPos - u_particleCam[3].xyz);
		float cosTheta = dot(view, sun);
		float g = 0.6;
		float hg = (1.0 - g * g) / pow(max(1.0 + g * g - 2.0 * g * cosTheta, 1e-3), 1.5);
		float rim = hg * 0.12 * (1.0 - density) * (1.0 - z * 0.5);
		vec3 direct = sunLight * sunVisible * (shadow * (0.6 + 0.4 * saturate(ndl * 0.5 + 0.5)) + rim);
		// Sky from above, darker underneath; a little light scattered many
		// times inside the cloud keeps its core from going black.
		vec3 ambient = sky * (0.8 + 0.2 * saturate(nl.y * 0.5 + 0.5)) + sunLight * mix(0.04, 0.1, sunVisible);
		// No brighter than a white surface facing the sun: a desert sun must
		// not burn the cloud to white.
		vec3 light = direct + ambient;
		vec3 limit = (sunLight + sky) * 0.95;
		// Lamps scatter through the whole puff, thin edges as much as the core.
		colour = albedo * (min(light, limit) + lamps * (0.55 + 0.45 * z));
		// Light per puff: dozens overlap in a cloud.
		alpha = density * v_color0.a * 0.4;
		// No hard line where the puff meets the road.
		alpha *= saturate(groundHeight / (radius * 0.45 + 0.05));
	}
	// Soft against the scene: fade as the puff's front nears what is behind it.
	if (u_particleParams.y > 0.5) {
		vec2 uv = gl_FragCoord.xy * u_particleParams.zw;
		float d = texture2D(s_particleDepth, uv).r;
		if (d > 0.0) {
			float scene = linearDepth(d);
			float front = v_viewPos.z - radius * z;
			alpha *= saturate((scene - front) / (radius * 0.6 + 0.05));
		}
	}
	// A camera inside the cloud does not see a wall of smoke: a big puff
	// thins out over more distance (draw_particles skips the ones nearer
	// than 0.35 m, where this reaches zero).
	alpha *= saturate((v_viewPos.z - 0.35) / (1.2 + radius * 0.35));
	colour = applyFog(colour, v_worldPos);
	gl_FragColor = vec4(colour * alpha, alpha);
}
