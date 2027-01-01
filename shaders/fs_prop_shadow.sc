$input v_texcoord0, v_texcoord1, v_texcoord2
#include <bgfx_shader.sh>
#include "shadow_cutout.sh"

void main()
{
    shadowCutout(v_texcoord0, v_texcoord1, v_texcoord2);
    gl_FragColor = vec4(0.0, 0.0, 0.0, 0.0);
}
