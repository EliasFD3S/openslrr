#include <bgfx_shader.sh>

uniform mat4 u_staticShadowMtx;
#if SKIN_INSTANCED
// The fifth instance vector supplies the first matrix of this pose.
uniform mat4 u_skinPalettes[192];
#define SKIN_BONE(ii) u_skinPalettes[first + ii]
#else
uniform mat4 u_skinBones[48];
#define SKIN_BONE(ii) u_skinBones[ii]
#endif

int boneIndex(float channel)
{
	int index = int(channel * 255.0 + 0.5);
	if (index < 0) index = 0;
	if (index > 47) index = 47;
	return index;
}

vec4 skinVec(vec4 rest, vec4 weight, vec4 index, int first)
{
	float sum = weight.x + weight.y + weight.z + weight.w;
	if (sum < 0.0001) return rest;
	int i0 = boneIndex(index.x);
	int i1 = boneIndex(index.y);
	int i2 = boneIndex(index.z);
	int i3 = boneIndex(index.w);
	vec4 skinned = vec4(0.0, 0.0, 0.0, 0.0);
	skinned += weight.x * mul(SKIN_BONE(i0), rest);
	skinned += weight.y * mul(SKIN_BONE(i1), rest);
	skinned += weight.z * mul(SKIN_BONE(i2), rest);
	skinned += weight.w * mul(SKIN_BONE(i3), rest);
	skinned /= sum;
	return skinned;
}

void main()
{
#if SKIN_INSTANCED
	int first = int(i_data4.x);
	mat4 model = mtxFromCols(i_data0, i_data1, i_data2, i_data3);
#else
	int first = 0;
	mat4 model = u_model[0];
#endif
	vec4 weight = vec4(a_texcoord1.x, a_texcoord1.y, a_texcoord2.x, a_texcoord2.y);
	vec4 position = skinVec(vec4(a_position, 1.0), weight, a_color0, first);
	position.w = 1.0;
	vec3 normal = skinVec(vec4(a_normal, 0.0), weight, a_color0, first).xyz;
	vec4 world = mul(model, position);
#if SKIN_INSTANCED
	gl_Position = mul(u_viewProj, world);
#else
	gl_Position = mul(u_modelViewProj, position);
#endif
	v_normal = mul(model, vec4(normal, 0.0)).xyz;
	v_texcoord0 = a_texcoord0;
	v_texcoord1 = vec2(0.0, 0.0);
	v_texcoord2 = vec2(0.0, 0.0);
	v_color0 = vec4(1.0, 1.0, 1.0, 1.0);
	v_tint = vec4(1.0, 1.0, 1.0, 1.0);
	v_staticShadow = mul(u_staticShadowMtx, world).xyz;
	v_worldPos = world.xyz;
}
