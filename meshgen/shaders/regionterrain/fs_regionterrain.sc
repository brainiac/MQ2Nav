$input v_color0, v_color1, v_texcoord0, v_texcoord1

#include "../common.sh"

SAMPLER2D(s_texDetailMask, 1);  // coverage map
SAMPLER2D(s_texDetail0, 2);     // detail map 1
SAMPLER2D(s_texDetail1, 3);     // detail map 2

// x = coverage map scale
uniform vec4 u_detailScale;

void main()
{
	vec3 detail = texture2D(s_texDetail0, v_texcoord0).rgb * v_texcoord1.x
		+ texture2D(s_texDetail1, v_texcoord0).rgb * v_texcoord1.y;
	vec3 coverage = texture2D(s_texDetailMask, v_texcoord0 * u_detailScale.x).rgb * 2.0;

	gl_FragColor = vec4(detail * coverage * v_color1.rgb * v_color0.rgb, 1.0);
}
