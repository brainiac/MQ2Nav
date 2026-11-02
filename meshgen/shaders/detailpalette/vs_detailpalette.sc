$input a_position, a_normal, a_texcoord0, a_color0
$output v_color0, v_texcoord0

#include "../common.sh"
#include "../staticmesh/staticmesh.sh"

void main()
{
	gl_Position = mul(u_modelViewProj, vec4(a_position, 1.0));

	vec3 worldPos = mul(u_model[0], vec4(a_position, 1.0)).xyz;
	vec3 worldNormal = normalize(mul(u_normalMatrix, vec4(a_normal, 0.0)).xyz);

	// Vertex alpha is this vertex's detail weight (0 or 1), not an ambient blend amount.
	vec3 shading = CalculateShading(a_color0.rgb, 1.0, worldNormal, worldPos);
	v_color0 = vec4(shading, a_color0.a * u_materialAlpha);

	v_texcoord0 = a_texcoord0;
}
