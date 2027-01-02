$input v_color0, v_color1, v_uv, v_worldPos, v_worldNormal, v_primary, v_halfVector, v_envUV, v_tangent, v_binormal, v_sun

#include "../common.sh"
#include "staticmesh.sh"
#include "material.sh"

SAMPLER2D(s_texColor, 0);

void main()
{
	vec4 baseColor = v_color0;

	if (u_hasTexture)
	{
		// Some invisible walls have actual textures.
		if (u_isInvisibleTexture && !u_showInvisibleTextures)
		{
			discard;
		}

		bool water = u_useMaterial && u_isWater;
		vec4 texColor = water ? vec4_splat(1.0) : texture2D(s_texColor, v_uv.xy);

		// Handle alpha test
		if (u_alphaRef > 0 && texColor.a < u_alphaRef)
		{
			discard;
		}

		if (u_useMaterial)
		{
			baseColor = ShadeMaterial(texColor, v_color0, v_color1, v_uv, v_worldPos, v_worldNormal,
				v_primary, v_halfVector, v_envUV, v_tangent, v_binormal, v_sun);
		}
		else
		{
			baseColor = vec4(texColor.rgb * baseColor.rgb, baseColor.a);
		}
	}
	else if (!u_showInvisibleTextures)
	{
		// Discard invisible walls without textures unless we're showing invisible textures.
		discard;
	}
	else if (u_alphaRef > 0 && baseColor.a < u_alphaRef)
	{
		// Handle alpha test for non-textured surfaces
		discard;
	}

	gl_FragColor = baseColor;
}
