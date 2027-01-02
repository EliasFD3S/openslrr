$input v_normal, v_texcoord0, v_texcoord1, v_texcoord2, v_color0, v_staticShadow, v_worldPos, v_tint

#include <bgfx_shader.sh>
#include "coat.sh"
#include "fog.sh"
#include "prop_lod.sh"

SAMPLERCUBE(s_sceneReflection, 4);
uniform vec4 u_color;
uniform vec4 u_alphaTest; // x: strength of the SCX4 environment layer

void main()
{
	applyPropLod(v_tint.w, gl_FragCoord.xy);
	// Untextured panes use straight alpha. Keep the authored tint on
	// transmitted light, including when the street behind it is dark.
	vec3 tint = u_color.rgb * v_tint.rgb;
	vec3 eye = mul(u_invView, vec4(0.0, 0.0, 0.0, 1.0)).xyz - v_worldPos;
	float distanceToEye = length(eye);
	float nn = dot(v_normal, v_normal);
	float a = u_color.a;
	if (distanceToEye > 0.001 && distanceToEye < 60.0 && nn > 1e-8) {
		vec3 v = eye / distanceToEye;
		vec3 n = v_normal * inversesqrt(nn);
		// The rear interface reflects through the tinted sheet twice.
		float f = coatFresnel(abs(dot(v, n)));
		float through = 1.0 - a;
		f = mix(f, 2.0 * f / (1.0 + f), through * through);
		// A car-centred probe is only local to nearby windows.
		float r = u_alphaTest.x * f * (1.0 - smoothstep(20.0, 60.0, distanceToEye));
		vec3 street = textureCubeLod(s_sceneReflection, reflect(-v, n), 0.0).rgb;
		float body = a * (1.0 - r);
		a = body + r;
		tint = sqrt((tint * tint * body + street * street * r) / max(a, 1e-5));
	}
	gl_FragColor = vec4(applyFog(tint, v_worldPos), a);
}
