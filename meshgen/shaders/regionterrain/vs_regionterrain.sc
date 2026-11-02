$input a_position, a_normal, a_texcoord0, a_texcoord1, a_color0, a_color1
$output v_color0, v_color1, v_texcoord0, v_texcoord1

#include "../common.sh"
#include "../staticmesh/staticmesh.sh"

void main()
{
	gl_Position = mul(u_modelViewProj, vec4(a_position, 1.0));

	vec3 worldPos = mul(u_model[0], vec4(a_position, 1.0)).xyz;
	vec3 worldNormal = normalize(mul(u_normalMatrix, vec4(a_normal, 0.0)).xyz);

	v_color0 = vec4(CalculateShading(a_color0.rgb, a_color0.a, worldNormal, worldPos), 1.0);

	// The vertex colour also tints the texture; 0.5 grey is neutral against the 2x coverage scale.
	v_color1 = u_useVertexShading > 0.5 ? a_color0 : vec4_splat(0.5);

	// The second uv set holds the two detail weights (0..1; a few stray values are clamped).
	v_texcoord0 = a_texcoord0;
	v_texcoord1 = saturate(a_texcoord1);
}
