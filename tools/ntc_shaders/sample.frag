#version 450
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_color;
layout(set = 0, binding = 0) uniform sampler2D tex;
void main() {
    // One hardware-filtered tap per fragment: the fixed-function baseline
    // an NTC decoder must beat on cost while it adds MLP math on top.
    o_color = texture(tex, v_uv);
}
