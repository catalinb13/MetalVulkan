#version 450
// pipestress.c patches the constant into a value of its own for each pipeline.
layout(location = 0) out uint o;
void main()
{
    o = 0x5EED0000u;
}
