#version 440 core
in vec2 vUV;
in vec4 vColor;

uniform sampler2D uTexture;
uniform vec4 uBlack;
uniform vec4 uWhite;
uniform int uTextured;
uniform int uShade;

out vec4 FragColor;

void main()
{
    if (uShade == 1)
    {
        float v = texture(uTexture, vUV).a;
        float fill = clamp(v * 2.0 - 1.0, 0.0, 1.0);
        float coverage = clamp(v * 2.0, 0.0, 1.0);
        vec3 rgb = mix(uBlack.rgb, vColor.rgb * uWhite.rgb, fill);
        FragColor = vec4(rgb, coverage * vColor.a * uWhite.a);
        return;
    }
    vec4 c = uWhite;
    if (uTextured != 0)
        c = mix(uBlack, uWhite, texture(uTexture, vUV));
    FragColor = c * vColor;
}