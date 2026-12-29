#pragma once

// MLN_DRAWABLE_SHADOWS: 1 on backends that ship a full directional cast-shadow implementation
// (caster + receiver shaders + an offscreen render target with a depth attachment).
//
// The shared shadow C++ plumbing — the renderer-owned ShadowPass in RenderOrchestrator and the
// per-layer caster/receiver/ground wiring in RenderFillExtrusionLayer — is gated on this macro so
// backends WITHOUT shadow shaders stay byte-identical to stock MapLibre. The renderer plumbing
// itself is backend-agnostic (it uses only gfx:: abstractions); only the three shaders + the
// depth-capable offscreen target are backend-specific.
//
// Metal and Vulkan draw fill extrusions instanced: the bucket holds one vertex per footprint corner,
// so the roof caster and receiver draw the footprint triangles, and a separate instanced WALL caster
// (ShadowDepthInstancedShader) builds the wall quads from the same per-edge buffer. OpenGL ES draws
// walls and roof from one vertex buffer. WebGPU can turn on here once it has the shaders and a depth
// target.
#if MLN_RENDER_BACKEND_METAL || MLN_RENDER_BACKEND_OPENGL || MLN_RENDER_BACKEND_VULKAN
#define MLN_DRAWABLE_SHADOWS 1
#else
#define MLN_DRAWABLE_SHADOWS 0
#endif
