// One group reduces an 8x8 block of a 256px face to three levels.
// Keep the sums in approximate linear light, matching fs_vehicle.
#include "bgfx_compute.sh"

SAMPLER2D(s_probeFace, 0);
IMAGE2D_WO(i_probeLevels, rgba8, 1);
SHARED vec3 area[16];

vec3 powerAt(ivec2 p)
{
    vec3 c = texelFetch(s_probeFace, p, 0).rgb;
    return c * c;
}

NUM_THREADS(4, 4, 1)
void main()
{
    ivec2 p = ivec2(gl_GlobalInvocationID.xy);
    ivec2 s = p * 2;
    vec3 a = (powerAt(s) + powerAt(s + ivec2(1, 0)) +
              powerAt(s + ivec2(0, 1)) + powerAt(s + ivec2(1, 1))) * 0.25;
    imageStore(i_probeLevels, p, vec4(sqrt(a), 1.0));
    int i = int(gl_LocalInvocationID.y * 4u + gl_LocalInvocationID.x);
    area[i] = a;
    barrier();
    if ((i & 5) == 0) {
        vec3 b = (a + area[i + 1] + area[i + 4] + area[i + 5]) * 0.25;
        imageStore(i_probeLevels, p / 2 + ivec2(0, 128), vec4(sqrt(b), 1.0));
        area[i] = b;
    }
    barrier();
    if (i == 0) {
        vec3 c = (area[0] + area[2] + area[8] + area[10]) * 0.25;
        imageStore(i_probeLevels, p / 4 + ivec2(64, 128), vec4(sqrt(c), 1.0));
    }
}
