$input v_color0, v_texcoord0

#include "../common.sh"

SAMPLER2D(s_texColor, 0);

void main()
{
	vec4 texColor = texture2D(s_texColor, v_texcoord0);
	gl_FragColor = vec4(texColor.rgb * v_color0.rgb, v_color0.a);
}
