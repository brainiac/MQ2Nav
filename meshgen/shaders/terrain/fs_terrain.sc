$input v_color0, v_color1, v_texcoord0, v_texcoord1

#include "../common.sh"

SAMPLER2D(s_texColor, 0);       // ecosystem colour, alpha = ecosystem coverage
SAMPLER2D(s_texDetailMask, 1);  // rgb = weights of detail maps 0..2
SAMPLER2D(s_texDetail0, 2);
SAMPLER2D(s_texDetail1, 3);
SAMPLER2D(s_texDetail2, 4);

// xyz = repeat of detail maps 0..2 across the tile, w = number of detail maps
uniform vec4 u_detailScale;

void main()
{
	vec4 eco = texture2D(s_texColor, v_texcoord0);
	vec3 color = eco.rgb;

	if (u_detailScale.w > 0.5)
	{
		vec3 mask = texture2D(s_texDetailMask, v_texcoord0).rgb;
		vec3 detail = texture2D(s_texDetail0, v_texcoord1 * u_detailScale.x).rgb * mask.r
			+ texture2D(s_texDetail1, v_texcoord1 * u_detailScale.y).rgb * mask.g
			+ texture2D(s_texDetail2, v_texcoord1 * u_detailScale.z).rgb * mask.b;
		color *= detail;
	}

	gl_FragColor = vec4(color * v_color1.rgb * v_color0.rgb, eco.a);
}
