SAMPLER2D(s_texNormal, 1);
SAMPLER2D(s_texCoverage, 2);
SAMPLER2D(s_texEnvironment, 3);

#include "water.sh"

// EQG files don't store the directions that the texture's U and V axes follow
// across the surface. The loader averages them at shared vertices and corrects
// mirrored UVs. The vertex shader uses those directions to light the normal map.

vec4 ShadeMaterial(vec4 diffuse, vec4 v_color0, vec4 v_color1, vec4 v_uv,
	vec3 v_worldPos, vec3 v_worldNormal, vec4 primary, vec3 halfVector, vec2 envUV,
	vec4 tangent, vec3 binormal, vec3 sun)
{
	bool full = u_material[0].z > 0.5;
	bool glow = u_material[0].w > 0.5;
	vec4 bump = vec4(0.0, 0.0, 1.0, 0.0);
	float emission = 0.0;

	if (u_material[0].x > 0.5)
	{
		if (u_isWater)
			bump.xyz = WaterBump(v_uv.xy, v_color0.a);
		else
		{
			bump = texture2D(s_texNormal, v_uv.xy);
			// CBSG1 and CBSGE1 store glow in blue instead of normal Z.
			// Read it before decoding XY and use the client's fixed Z of 0.9.
			emission = glow ? bump.b : 0.0;
			bump.xyz = bump.xyz * 2.0 - 1.0;
			if (glow)
				bump.z = 0.9;
		}
	}

	// Fade to the mesh normal at vertices with collapsed or missing UVs.
	vec3 flatNormal = vec3(0.0, 0.0, 1.0);
	vec3 mapped = mix(flatNormal, bump.xyz, tangent.w);
	vec3 n = dot(mapped, mapped) > 1e-8 ? normalize(mapped) : flatNormal;

	// The vertex shader already included ambient, bounce and all unbumped lights.
	vec3 light = v_color0.rgb + emission;
	if (u_bumpSun)
	{
		light += u_directionalLightColor.rgb * v_color0.a * saturate(dot(n, sun));
	}

	vec3 pointColor = u_pointLightColor[0].rgb * primary.w;
	float incidence = dot(n, primary.xyz);
	if (u_isWater)
	{
		// Water accepts light from either side of the rippled surface.
		light += pointColor * abs(incidence);

		// Fresnel and reflection need the ripple direction back in world space.
		vec3 ripple = tangent.xyz * n.x + binormal * n.y + v_worldNormal * n.z;
		vec3 worldNormal = dot(ripple, ripple) > 1e-8 ? normalize(ripple) : normalize(v_worldNormal);

		return ShadeWater(normalize(u_material[2].xyz - v_worldPos), worldNormal, light);
	}

	// Full and SB normalize the interpolated light direction before the dot product.
	if (u_isMPL && u_material[1].x > 0.0)
	{
		incidence *= mix(1.0, inversesqrt(max(dot(primary.xyz, primary.xyz), 1e-12)), tangent.w);
	}

	vec3 pointDiffuse = pointColor * saturate(incidence);
	light += pointDiffuse;

	// Full 2UV has separate coverage coordinates. Other MPL materials tile
	// coverage over the diffuse UVs. The 2x factors make mid-gray neutral.
	if (u_material[0].y > 0.5)
	{
		vec2 uv = full ? v_uv.zw : v_uv.xy * u_material[1].y;
		diffuse.rgb = saturate(diffuse.rgb * texture2D(s_texCoverage, uv).rgb * 2.0);
	}

	if (u_useVertexTint)
	{
		diffuse.rgb = saturate(diffuse.rgb * v_color1.rgb * 2.0);
	}

	if (u_material[1].z > 0.0)
	{
		diffuse.rgb += texture2D(s_texEnvironment, envUV).rgb * (0.25 * u_material[1].z);
	}

	vec3 specular = vec3_splat(0.0);
	if (u_material[1].x > 0.0 && primary.w > 0.0)
	{
		vec3 halfDir = halfVector * inversesqrt(max(dot(halfVector, halfVector), 1e-12));
		float power = pow(saturate(dot(n, halfDir)), u_material[1].x);

		// Full 2UV stores specular strength in vertex tint alpha. The other
		// specular materials use the normal map's alpha channel.
		float mask = (full ? v_color1.a : bump.a) * tangent.w;

		// MPL tints highlights with diffuse color. CBS scales them by light incidence.
		if (u_isMPL)
			specular = diffuse.rgb * pointColor * power * mask;
		else
			specular = saturate(pointDiffuse * power * mask);
	}

	return vec4(diffuse.rgb * light + specular, u_materialAlpha);
}
