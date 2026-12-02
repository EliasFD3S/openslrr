$input v_worldPos
// Depth only (#613): the depth targets have no colour attachment.
#include <bgfx_shader.sh>
void main()
{
    gl_FragColor = vec4(v_worldPos.x * 0.0, 0.0, 0.0, 0.0);
}
