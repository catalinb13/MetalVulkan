#version 450
// Fullscreen triangle; pipestress.c patches the constant into a value of its own for each pipeline.
void main()
{
    vec2 uv = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
    if (gl_VertexIndex == 0x5EED1111)
        gl_Position.w = 2.0;
}
