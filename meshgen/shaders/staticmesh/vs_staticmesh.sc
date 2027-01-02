$input a_position, a_normal, a_color0, a_color1, a_texcoord0, a_texcoord1, a_tangent, a_bitangent
$output v_color0, v_color1, v_uv, v_worldPos, v_worldNormal, v_primary, v_halfVector, v_envUV, v_tangent, v_binormal, v_sun

#include "../common.sh"
#include "staticmesh.sh"

vec3 ToTextureSpace(vec3 direction, vec3 t, vec3 b, vec3 n)
{
	// Without UV directions only the component along the mesh normal is known.
	// Keep it in Z so neighboring vertices still interpolate in the same space.
	if (dot(t, t) == 0.0)
		return vec3(0.0, 0.0, dot(direction, n) * inversesqrt(max(dot(direction, direction), 1e-12)));

	vec3 local = vec3(dot(direction, t), dot(direction, b), dot(direction, n));
	return local * inversesqrt(max(dot(local, local), 1e-12));
}

void main()
{
	// Transform position by model-view-projection matrix
	gl_Position = mul(u_modelViewProj, vec4(a_position, 1.0));

	// Pass world-space position and normal for fragment shader lighting
	v_worldPos = mul(u_model[0], vec4(a_position, 1.0)).xyz;
	v_uv = vec4(a_texcoord0, a_texcoord1);
	v_color1 = a_color1;

	v_primary = vec4_splat(0.0);
	v_halfVector = vec3_splat(0.0);
	v_envUV = vec2_splat(0.0);
	v_tangent = vec4_splat(0.0);
	v_binormal = vec3_splat(0.0);
	v_sun = vec3_splat(0.0);

	if (u_useMaterial)
	{
		v_worldNormal = normalize(mul(u_normalMatrix, vec4(a_normal, 0.0)).xyz);

		// The client reverses both texture axes when converting light directions.
		// A zero W marks vertices without usable texture coordinates.
		if (a_tangent.w > 0.0 && a_bitangent.w > 0.0)
		{
			v_tangent.xyz = normalize(mul(u_model[0], vec4(1.0 - 2.0 * a_tangent.xyz, 0.0)).xyz);
			v_tangent.w = 1.0;
			v_binormal = normalize(mul(u_model[0], vec4(1.0 - 2.0 * a_bitangent.xyz, 0.0)).xyz);
		}

		if (u_bumpSun)
		{
			v_sun = ToTextureSpace(-u_directionalLightNormal.xyz, v_tangent.xyz, v_binormal, v_worldNormal);
		}

		// Leave only the lights that need the sampled normal for the fragment shader.
		v_color0.rgb = CalculateShading(a_color0.rgb, a_color0.a, v_worldNormal, v_worldPos,
			u_bumpSun, u_bumpPoint);
		v_color0.a = u_isWater ? gl_Position.w / 300.0 : a_color0.a;

		vec3 eye = normalize(u_material[2].xyz - v_worldPos);
		if (u_bumpPoint && u_pointLightShading > 0.5 && u_pointLightPosRadius[0].w > 0.0)
		{
			// The client interpolates direction and quadratic falloff separately.
			vec3 delta = u_pointLightPosRadius[0].xyz - v_worldPos;
			vec3 scaled = delta / u_pointLightPosRadius[0].w;
			v_primary.xyz = ToTextureSpace(delta, v_tangent.xyz, v_binormal, v_worldNormal);
			v_primary.w = 1.0 - saturate(dot(scaled, scaled));
			v_halfVector = ToTextureSpace(eye, v_tangent.xyz, v_binormal, v_worldNormal) + v_primary.xyz;
		}
		if (u_material[1].z > 0.0)
		{
			// Project the reflection onto a 2D sphere map. Clamp at the downward pole.
			vec3 r = reflect(eye, v_worldNormal);
			v_envUV = 0.5 + r.xz / sqrt(max(0.00001, 8.0 * (1.0 + r.y)));
		}
	}
	else
	{
		v_worldNormal = normalize(mul(u_normalMatrix, vec4(a_normal, 1.0)).xyz);
		vec3 baseColor = CalculateShading(a_color0.rgb, a_color0.a, v_worldNormal, v_worldPos);
		if (u_useVertexTint)
			baseColor *= a_color1.rgb;
		v_color0 = vec4(baseColor, u_materialAlpha);
	}
}
