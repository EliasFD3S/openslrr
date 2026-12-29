$input a_position, a_normal, a_texcoord0, a_texcoord1, a_texcoord2, a_texcoord3, a_color0, i_data0, i_data1, i_data2, i_data3, i_data4
$output v_normal, v_texcoord0, v_texcoord1, v_texcoord2, v_color0, v_staticShadow, v_worldPos, v_tint, v_material

// vs_mesh_inst for map props drawn from texture arrays (#619): the same
// placement instancing, plus the vertex's material row.
#include <bgfx_shader.sh>
#ifdef SLRR_4BIT_RASTER
#include "subpixel_depth.sh"
#endif

uniform mat4 u_staticShadowMtx;

void main()
{
	mat4 world = mtxFromCols(i_data0, i_data1, i_data2, i_data3);
	vec4 position = mul(world, vec4(a_position, 1.0));
	gl_Position = mul(u_viewProj, position);
	v_normal = mul(world, vec4(a_normal, 0.0)).xyz;
	v_texcoord0 = a_texcoord0;
	v_texcoord1 = a_texcoord1;
	v_texcoord2 = a_texcoord2;
	v_color0 = a_color0;
	v_tint = i_data4;
	// The section's row in the material table (#619).
	v_material = a_texcoord3.x;
#ifdef SLRR_4BIT_RASTER
	gl_Position.z = subpixelDepth(gl_Position, position.xyz, v_normal);
#endif
	// Night overlays (#264): the same relative depth bias as vs_mesh (#281),
	// no geometry offset. The flag rides in the instance colour's w (2 for
	// overlays, 1 otherwise): a u_alphaTest uniform in this shader made the
	// harness render thread ~45 ms per frame.
	if (i_data4.w > 1.5)
		gl_Position.z += gl_Position.z * 1e-4;
	v_worldPos = position.xyz; // Unbiased physical position for lighting.
	float nl = dot(v_normal, v_normal);
	if (nl > 1e-8)
		position.xyz += v_normal * (0.05 / sqrt(nl));
	v_staticShadow = mul(u_staticShadowMtx, position).xyz;
}
