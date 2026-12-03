// Map props from texture arrays (#619): copies the frame's draw commands,
// written by the host into a compute-readable index buffer (uint32, the
// only integer view bgfx gives a host-written buffer), into the indirect
// buffer the props are drawn from (bgfx indirect buffers are written on the
// GPU only). Each command is eight uints: index count, instance count, first
// index, base vertex, first instance, then padding.
#include "bgfx_compute.sh"

BUFFER_RO(s_propCommands, uint, 0);
BUFFER_WO(s_propIndirect, uvec4, 1);
uniform vec4 u_propCommandCount;

NUM_THREADS(64, 1, 1)
void main()
{
	uint command = gl_GlobalInvocationID.x;
	if (command >= uint(u_propCommandCount.x)) return;
	uint at = command * 8u;
	s_propIndirect[command * 2u] = uvec4(s_propCommands[at], s_propCommands[at + 1u],
	                                     s_propCommands[at + 2u], s_propCommands[at + 3u]);
	s_propIndirect[command * 2u + 1u] = uvec4(s_propCommands[at + 4u], 0u, 0u, 0u);
}
