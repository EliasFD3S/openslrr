// Match caster silhouettes across instanced props, single meshes and skins.
SAMPLER2D(s_texColor, 0);
uniform vec4 u_staticShadowParams; // y alpha reference, z diffuse UV channel

void shadowCutout(vec2 uv0, vec2 uv1, vec2 uv2)
{
    if (u_staticShadowParams.y >= 0.0) {
        vec2 uv = u_staticShadowParams.z > 1.5 ? uv2 : u_staticShadowParams.z > 0.5 ? uv1 : uv0;
        if (texture2D(s_texColor, uv).a <= u_staticShadowParams.y)
            discard;
    }
}
