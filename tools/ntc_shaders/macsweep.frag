#version 450
// Synthetic ALU sweep: 4 independent accumulators (like independent dot
// products in an MLP layer) so ILP is available and the compiler cannot
// closed-form the loop. Effective MACs/texel = MAC_ITERS4 * 16
// (4 accumulators x vec4 FMA x 4 lanes). -DMAC_ITERS4=N at compile time.
#ifndef MAC_ITERS4
#define MAC_ITERS4 4
#endif
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_color;
layout(push_constant) uniform PC { vec2 res; } pc;
void main() {
    vec2 uv = v_uv;
    vec4 a0 = vec4(uv.x, uv.y, uv.y * 0.5, 1.0);
    vec4 a1 = vec4(uv.y, uv.x * 0.5, 1.0, uv.x);
    vec4 a2 = vec4(uv.x * uv.y, 1.0, uv.x, uv.y * 0.5);
    vec4 a3 = vec4(1.0, uv.y * uv.y, uv.x * 0.25, uv.y);
    vec4 b0 = vec4(1.0 / 512.0, 1.0 / 256.0, 1.0 / 128.0, 1.0 / 64.0);
    vec4 b1 = vec4(1.0 / 256.0, 1.0 / 128.0, 1.0 / 64.0, 1.0 / 512.0);
    vec4 b2 = vec4(1.0 / 128.0, 1.0 / 64.0, 1.0 / 512.0, 1.0 / 256.0);
    vec4 b3 = vec4(1.0 / 64.0, 1.0 / 512.0, 1.0 / 256.0, 1.0 / 128.0);
    vec4 acc0 = a0, acc1 = a1, acc2 = a2, acc3 = a3;
    for (int i = 0; i < MAC_ITERS4; i++) {
        acc0 = fma(a0, b0, acc0);
        acc1 = fma(a1, b1, acc1);
        acc2 = fma(a2, b2, acc2);
        acc3 = fma(a3, b3, acc3);
        a0.x += b0.x; a1.y += b1.y; a2.z += b2.z; a3.w += b3.w;
    }
    o_color = (acc0 + acc1 + acc2 + acc3) * 0.25;
}
