$input a_position, a_normal, a_texcoord0, a_texcoord1, a_color0, a_color1
$output v_color0, v_color1, v_texcoord0, v_texcoord1

#include "../common.sh"
#include "../staticmesh/staticmesh.sh"

void main()
{
	gl_Position = mul(u_modelViewProj, vec4(a_position, 1.0));

	vec3 worldPos = mul(u_model[0], vec4(a_position, 1.0)).xyz;
	vec3 worldNormal = normalize(mul(u_normalMatrix, vec4(a_normal, 0.0)).xyz);

	// a_color0 = baked lighting, a_color1 = vertex colour (applied as a 2x tint).
	v_color0 = vec4(CalculateShading(a_color0.rgb, a_color0.a, worldNormal, worldPos), 1.0);
	v_color1 = u_useVertexTint ? vec4(a_color1.rgb * 2.0, 1.0) : vec4_splat(1.0);

	v_texcoord0 = a_texcoord0;
	v_texcoord1 = a_texcoord1;
}
