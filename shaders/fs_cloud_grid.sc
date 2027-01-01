$input v_texcoord0

#include <bgfx_shader.sh>
#include "clouds.sh"

void main()
{
    // The second pass evaluates the same three samples as a receiver.
    // The first pass binds a dummy grid and zero shadow strength.
    if (u_cloudShadow.w > 0.0) {
        vec2 xz = u_cloudField.xy + (v_texcoord0 - vec2(0.5, 0.5)) * 256.0;
        vec3 sun = normalize(vec3(u_cloudField.z, 1.0, u_cloudField.w));
        float transmission = cloudShadow(vec3(xz.x, 0.0, xz.y), sun);
        gl_FragColor = vec4(transmission, 0.0, 0.0, 1.0);
        return;
    }
    // Nine slices, one per integer height touched by either octave.
    // Storing neighbours together lets the ray use two point reads.
    vec2 pixel = floor(v_texcoord0 * vec2(128.0, 1152.0));
    float slice = floor(pixel.y / 128.0);
    vec2 offset = slice < 3.0 ? u_cloudGrid.xy : u_cloudGrid.zw;
    vec3 p = vec3(pixel.x + offset.x, slice + 2.0, pixel.y - slice * 128.0 + offset.y);
    gl_FragColor = vec4(cloudHash(p), cloudHash(p + vec3(1.0, 0.0, 0.0)),
                       cloudHash(p + vec3(0.0, 0.0, 1.0)), cloudHash(p + vec3(1.0, 0.0, 1.0)));
}
