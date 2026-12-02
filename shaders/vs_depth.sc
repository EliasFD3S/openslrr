$input a_position
$output v_worldPos
// Depth only (#613): the static depth cells, map props merged in world space
// with positions alone (12 bytes a vertex). Like vs_shadow, the model
// transform (the floating-origin offset) stays apart from the view-projection.
#include <bgfx_shader.sh>
void main()
{
    vec4 relativeWorld = mul(u_model[0], vec4(a_position, 1.0));
    gl_Position = mul(u_viewProj, relativeWorld);
    v_worldPos = relativeWorld.xyz;
}
