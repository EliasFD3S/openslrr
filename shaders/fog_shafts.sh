// Volumetric light shafts in the weather fog (#612), for fs_mesh and
// fs_vehicle (they include scene_shadow.sh, fog.sh and clouds.sh first).
// The sun light the fog scatters toward the eye is weighted by how much of
// the view ray is sunlit: twelve steps through the sun's shadow cascades over
// the shadowed range, the cloud shadow once at its middle. Trees, buildings
// and clouds then cut lit and dark shafts into the fog. Skipped where the fog
// is too thin to show them.

// One hardware-filtered tap of the cascade atlas (no receiver gradient: the
// samples sit in the air, not on a surface).
float fogShadowTap(vec3 world, float distanceToEye)
{
	vec4 w = vec4(world - u_shadowOrigin.xyz, 1.0);
	vec3 p;
	vec2 tile;
	if (distanceToEye < u_shadowRanges.x) { p = mul(u_shadowCascades[0], w).xyz; tile = vec2(0.0, 0.0); }
	else if (distanceToEye < u_shadowRanges.y) { p = mul(u_shadowCascades[1], w).xyz; tile = vec2(0.5, 0.0); }
	else if (distanceToEye < u_shadowRanges.z) { p = mul(u_shadowCascades[2], w).xyz; tile = vec2(0.0, 0.5); }
	else { p = mul(u_shadowCascades[3], w).xyz; tile = vec2(0.5, 0.5); }
	if (p.x <= 0.0 || p.y <= 0.0 || p.x >= 1.0 || p.y >= 1.0 || p.z <= 0.0 || p.z >= 1.0) return 1.0;
	return shadow2D(s_staticShadow, vec3(p.xy * 0.5 + tile, p.z - 0.0005));
}

// Sunlit share of the fog light along `view` over `len` metres.
float fogSunLit(vec3 view, float len, float density, vec2 pixel)
{
	if (u_fogColor.a < 0.5 || u_fogSunDir.w < 0.5 || u_staticShadowParams.x <= 0.0 ||
	    u_shadowRanges.x <= 0.0) return 1.0;
	if (dot(u_fogSun.rgb, vec3(1.0, 1.0, 1.0)) < 1e-4) return 1.0;
	float reach = min(len, u_shadowRanges.w);
	// Too little fog over the shadowed range to show a shaft.
	if (density * reach < 0.05 || reach < 1.0) return 1.0;
	float jitter = fract(52.9829189 * fract(dot(pixel, vec2(0.06711056, 0.00583715))));
	float sum = 0.0;
	for (int i = 0; i < 12; ++i) {
		float s = (float(i) + jitter) / 12.0 * reach;
		sum += fogShadowTap(u_fogEye.xyz + view * s, s);
	}
	vec3 middle = u_fogEye.xyz + view * (reach * 0.5);
	float nearLit = sum > 0.0 ? sum / 12.0 * cloudShadow(middle, u_fogSunDir.xyz) : 0.0;
	// The near segment's share of all the light the fog sends along the ray.
	float nearShare = (1.0 - exp(-density * reach)) / max(1.0 - exp(-density * len), 1e-4);
	return mix(1.0, nearLit, saturate(nearShare));
}

// For premultiplied glass, fog covers the same fraction as the tint.
// Reflected light is already additive and only needs attenuation.
vec3 applyFogShaftsAlpha(vec3 colour, vec3 world, vec2 pixel, float coverage)
{
	if (u_fogColor.a < 0.5) return colour;
	vec3 delta = world - u_fogEye.xyz;
	float len = length(delta);
	vec3 view = delta / max(len, 1e-3);
	float depth = fogHeightDepth(u_fogEye.xyz, delta, len);
	float lit = fogSunLit(view, len, depth / max(len, 1e-3), pixel);
	return mix(fogInscatter(view, lit) * coverage, colour, fogTransmissionAt(len, depth));
}

vec3 applyFogShafts(vec3 colour, vec3 world, vec2 pixel)
{
	return applyFogShaftsAlpha(colour, world, pixel, 1.0);
}

vec3 applySkyFogShafts(vec3 colour, vec3 ray, vec2 pixel)
{
	if (u_fogColor.a < 0.5 || u_fogRange.z <= 0.0) return colour;
	float len = 20000.0;
	float density = fogHeightDepth(u_fogEye.xyz, ray * len, len) / len;
	return applySkyFogLit(colour, ray, fogSunLit(ray, len, density, pixel));
}
