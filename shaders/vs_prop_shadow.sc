$input a_position, a_texcoord0, a_texcoord1, a_texcoord2, i_data0, i_data1, i_data2, i_data3
$output v_texcoord0, v_texcoord1, v_texcoord2
// Instanced shadow props have no aperture, emission overlay or grid bias.
// Keep the same matrix order as vs_mesh_inst and all three cutout UV sets.
#include <bgfx_shader.sh>

void main()
{
    mat4 world = mtxFromCols(i_data0, i_data1, i_data2, i_data3);
    vec4 position = mul(world, vec4(a_position, 1.0));
    gl_Position = mul(u_viewProj, position);
    v_texcoord0 = a_texcoord0;
    v_texcoord1 = a_texcoord1;
    v_texcoord2 = a_texcoord2;
}
