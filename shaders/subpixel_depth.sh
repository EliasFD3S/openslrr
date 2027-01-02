// A rasterizer with four bits of subpixel precision rounds each vertex to
// 1/16 pixel. At a slant, interpolating the original depth between rounded
// corners gives different depths to two tessellations of the same plane.
// Evaluate the vertex's tangent plane at that sample before the overlay
// bias. Only z changes. A nearly edge-on normal cannot produce a large jump.
float subpixelDepth(vec4 clip, vec3 position, vec3 normal)
{
	if (clip.w <= 1e-4)
		return clip.z;

	vec4 plane = mul(vec4(normal, -dot(normal, position)), u_invViewProj);
	if (abs(plane.z) <= 1e-6)
		return clip.z;

	vec2 grid = u_viewRect.zw * 8.0; // 16 subdivisions per pixel, NDC spans two units
	vec2 projected = clip.xy * grid / clip.w;
	vec2 delta = (floor(projected + 0.5) - projected) * clip.w / grid;
	float correction = dot(plane.xy, delta) / plane.z;
	float limit = abs(clip.z) * 0.00035;
	return clip.z - clamp(correction, -limit, limit);
}
