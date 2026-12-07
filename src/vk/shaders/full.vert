#version 450
// Full-screen triangle for the one-off post passes (capture, blur, backdrop composite).
//
// Vulkan's clip space is Y-down once the viewport has a positive height (which the backend always
// sets), so NDC (-1,-1) is the target's top-left pixel. uv below therefore has v = 0 at the top,
// exactly like Metal's fullscreen vertex, and every fragment shader can use it unchanged.

layout(location = 0) out vec2 vUV;

void main() {
    vec2 uv = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
    gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
    vUV = uv;
}