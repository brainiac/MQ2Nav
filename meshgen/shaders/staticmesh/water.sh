vec3 WaterBump(vec2 uv, float depthFade)
{
	// Scroll two samples of the same normal map independently. The second
	// repeats twice as often, adding smaller ripples over the first layer.
	uv *= u_material[4].w;
	vec4 slide = u_material[3] * u_material[2].w;

	// Adding the samples and subtracting one averages two normals decoded
	// from [0, 1] to [-1, 1]. ShadeMaterial normalizes the combined ripple.
	vec3 bump = texture2D(s_texNormal, uv - slide.xy).rgb
		+ texture2D(s_texNormal, uv * 2.0 + slide.zw).rgb - 1.0;
	// The client flattens distant ripples by biasing the normal toward +Z
	// as clip-space W approaches 300, before computing lighting and Fresnel.
	bump.z += 2.0 * saturate(depthFade);
	return bump;
}

vec4 ShadeWater(vec3 eye, vec3 n, vec3 light)
{
	// Facing runs from 0 looking straight down the ripple normal to 1 at
	// grazing angles. Color follows this directly, reflection uses a power curve.
	float facing = 1.0 - saturate(dot(eye, n));
	float fresnel = mix(u_material[4].x, 1.0, pow(facing, u_material[4].y));
	vec3 color = mix(u_material[5].rgb, u_material[6].rgb, facing);

	// The reflected ray's upward component controls how much sky light we see.
	// shortcut: approximate sky radiance until MeshGen supplies a sky cubemap.
	vec3 sky = u_globalAmbient.rgb + u_directionalLightColor.rgb * saturate(reflect(-eye, n).y);
	color = color * light + sky * u_material[7].rgb * u_material[4].z * fresnel;

	// The client's 2.9 multiplier makes opacity saturate before reflection does.
	return vec4(color, saturate(fresnel * 2.9) * u_materialAlpha);
}
