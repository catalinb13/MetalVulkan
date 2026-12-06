#version 460
// Fullscreen triangle from gl_VertexIndex, scaled by the uniform buffer of set 0.
layout(set = 0, binding = 0) uniform U { vec4 color; vec4 scale; } u;
void main()
{
    vec2 uv = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    gl_Position = vec4((uv * 2.0 - 1.0) * u.scale.xy, 0.0, 1.0);
}
