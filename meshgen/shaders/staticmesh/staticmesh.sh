
// x = texture bound
// y = show invisible
// z = is transparent texture
// w = per-pixel material effects
uniform vec4 u_textureFlags;

#define u_useMaterial (u_textureFlags.w > 0.5)
#define u_hasTexture (u_textureFlags.x > 0.5)
#define u_isInvisibleTexture (u_textureFlags.z > 0.5)
#define u_showInvisibleTextures (u_textureFlags.y > 0.5)

// RenderBatchManager::BindMaterial packs each row in xyzw order:
// [0] Has normal map, has coverage map, Full 2UV, glow
// [1] Shininess, coverage scale, environment strength, lighting family
// [2] World-space camera position (xyz), animation time in seconds (w)
// Only water draws upload the remaining rows:
// [3] UV scroll rates for the first (xy) and second (zw) normal samples
// [4] Fresnel bias, Fresnel power, reflection amount, UV scale
// [5] Face-on water color, [6] grazing water color, [7] reflection tint
uniform vec4 u_material[8];

// CB bumps the sun, CBS bumps both lights, MPL and water bump point light 0.
#define u_bumpSun (u_material[1].w <= 1.0)
#define u_bumpPoint (u_material[1].w >= 1.0)
#define u_isMPL (u_material[1].w == 2.0)
#define u_isWater (u_material[1].w == 3.0)

// x: 1.0 = use vertex colors, 0.0 = white
// y: material alpha
// z: has vertex tint
// w: point light mode
uniform vec4 u_shadingMode;

#define u_useVertexShading (u_shadingMode.x)
#define u_materialAlpha (u_shadingMode.y)
#define u_useVertexTint (u_shadingMode.z > 0.5)
#define u_pointLightShading (u_shadingMode.w)    // 0: off, 1: on

uniform vec4 u_globalAmbient;
uniform vec4 u_specialAmbient;

// Directional light
uniform vec4 u_directionalLightColor;
uniform vec4 u_directionalLightBounceColor;
uniform vec4 u_directionalLightNormal;

// Normal matrix (world inverse transpose) for correct normal transformation
uniform mat4 u_normalMatrix;

// Point lights
uniform vec4 u_pointLightPosRadius[3];       // xyz = world position, w = radius
uniform vec4 u_pointLightColor[3];           // rgb = color

vec3 CalculatePointLightShading(int lightNumber, vec3 normal, vec3 worldPos)
{
	float radius = u_pointLightPosRadius[lightNumber].w;
	if (radius <= 0.0)
		return vec3_splat(0.0);

	vec3 lightVec = u_pointLightPosRadius[lightNumber].xyz - worldPos;
	float attenuation = 1.0f - saturate(dot(lightVec / radius, lightVec / radius));

	vec3 lightColor = u_pointLightColor[lightNumber].rgb;
	return lightColor * saturate(dot(normal, normalize(lightVec))) * attenuation;
}

vec3 CalculateShading(float3 diffuseColor, float blendAmount, vec3 normal, vec3 worldPos,
	bool deferSun, bool deferPoint)
{
	vec3 result;

	// Calculate diffuse color and ambient lighting
	if (u_useVertexShading)
	{
		result = diffuseColor
			+ u_specialAmbient.rgb
			+ (u_globalAmbient.rgb * blendAmount)
			;
	}
	else
	{
		result = vec3_splat(1.0);
	}

	// Bounce always uses the mesh normal, even when direct sunlight uses the normal map.
	if (!deferSun)
		result += u_directionalLightColor.rgb * max(0.0, dot(normal, -u_directionalLightNormal.xyz)) * blendAmount;
	result = result
		+ (u_directionalLightBounceColor.rgb
			* max(0.0, dot(normal, u_directionalLightNormal.xyz))
			* blendAmount)
		;

	// Apply point light shading
	if (u_pointLightShading > 0.5)
	{
		if (!deferPoint)
			result += CalculatePointLightShading(0, normal, worldPos);
		result = result
			+ CalculatePointLightShading(1, normal, worldPos)
			+ CalculatePointLightShading(2, normal, worldPos);
	}

	return result;
}

vec3 CalculateShading(float3 diffuseColor, float blendAmount, vec3 normal, vec3 worldPos)
{
	return CalculateShading(diffuseColor, blendAmount, normal, worldPos, false, false);
}