#version 460
layout(set = 0, binding = 0) uniform U { vec4 color; vec4 scale; } u;
layout(location = 0) out vec4 color;
void main() { color = u.color; }
