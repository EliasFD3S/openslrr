$input a_position
$output v_worldPos

#include <bgfx_shader.sh>

uniform vec4 u_alphaTest;

void main()
{
	if (u_alphaTest.y < 0.0) {
		// A full-screen triangle at reverse-Z clear. Unproject a ray
		// relative to the eye to avoid subtracting large map coordinates.
		gl_Position = vec4(a_position.xy, 0.0, 1.0);
		vec3 ray = mul(u_invProj, vec4(a_position.xy, 0.5, 1.0)).xyz;
		v_worldPos = mul(u_invView, vec4(ray, 0.0)).xyz;
	} else {
		// An explicit skydome in a script viewport is centred on its model.
		gl_Position = mul(u_modelViewProj, vec4(a_position, 1.0));
		v_worldPos = mul(u_model[0], vec4(a_position, 0.0)).xyz;
	}
}
