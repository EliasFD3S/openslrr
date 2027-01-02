$input a_position, a_normal, a_texcoord0, a_texcoord3, i_data0, i_data1, i_data2, i_data3, i_data4
$output v_normal, v_texcoord0, v_worldPos, v_tint, v_material

#define PROP_ARRAY_BASE_ONLY 1
#include "vs_mesh_arr_body.sh"
