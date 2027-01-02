# Vulkan compute passes in an existing application

Build the example from an installed desktop SDK with Vulkan enabled. The
example owns its instance, device and graphics queue. It uses the platform's
Vulkan development package. The SDK includes the compiled shaders.

```sh
cmake -S examples/VulkanCompute -B build/compute -DCMAKE_PREFIX_PATH="$PWD"
cmake --build build/compute
ctest --test-dir build/compute --output-on-failure
```

The test reads results back to check the compute passes. In a game, keep
the outputs on the device. Use the same graphics queue with compute support
for all passes, one set of bindings per frame in flight, and a fence before
reusing a frame's resources. The wrappers accept an optional pipeline cache.
Link the host application to `Alpha::Engine` and `Vulkan::Vulkan`.

## Forward+ light masks

`ForwardPlus` tests light spheres in camera space against 16 × 16 pixel
tiles. Positive X points right, positive Y down, positive Z forward.
`record` takes the active light count and the vertical focal length
`1/tan(verticalFovRadians/2)`. A negative radius marks an unbounded source.
Supply one optional `ForwardPlus::Depth` per tile for conservative opaque
receiver bounds in linear Z. Omit the depth input for transparent receivers.

Each frame uses three storage-buffer descriptors. Allocate the output
buffer with exactly `LightTiles(width, height, capacity).maskBytes()` bytes.
Use the same zero-origin viewport and light order in the fragment shader.
The GLSL helper header is in the installed include directory.

```glsl
#include "Alpha/Renderer/Vulkan/ForwardPlusTiles.hpp"
layout(set=1, binding=0, std430) readonly buffer LightMasks { uint masks[]; };
// Inside the fragment entry point
uvec2 tiles = alphaLightTiles(extent);
uvec2 tile = uvec2(gl_FragCoord.xy) / ALPHA_LIGHT_TILE;
for (uint block = 0; block < (activeLights + 31u) / 32u; ++block) {
    uint mask = masks[alphaLightWord(tile, tiles, block)];
    while (mask != 0u) shadeLight(alphaPopLight(mask, block));
}
```

## GPU particles

Use `GpuParticles::Slot` for each emitter and frame in flight. Allocate two
storage-buffer descriptors and a vertex buffer with both storage and vertex
usage, sized for `capacity * sizeof(GpuParticles::Sprite)`. Call `simulate`
before opening the graphics pass. The kernel evaluates a fixed emitter at
absolute time in seconds. The seed reproduces the same GPU trajectories
after a seek. Moving the origin moves the whole effect. When over budget
the newest particles survive. The CPU `ParticlePool` keeps its own random
sequence and drop policy.

```cpp
using namespace Alpha::Engine::Render::vulkan;
// Inside a compatible render pass with viewport and scissor set
const GpuParticles::Draw draw{spritePipeline, pipelineLayout, atlas};
if (auto s = particles.draw(cmd, sparks, draw, extent); !s) return s;
```

The built-in sprite layout uses four per-instance `vec4` attributes on
binding 2, in order of two pairs of corners, RGBA and the UV rectangle.
Draw six triangle-list vertices in corner order `0,1,2,2,3,0`.
The vertex shader reads a pixel-to-NDC scale at push constant offset 64.
The texture descriptor set is set 0. A custom pipeline can use the same
vertex buffer and `sparks.count()` directly.

## Temporal anti-aliasing

Use `<Alpha/Renderer/Vulkan/TemporalResolve.hpp>` for a per-view LDR
resolve. Supply a sampled scene image in shader-read-only layout, a
storage buffer containing one `TemporalResolve::Motion` per pixel and a
separate RGBA8 UNORM storage and sampled image. The motion vector is
previous minus current pixel position including jitter. Its Z fields are
positive linear depths for the current surface and its expected position in
the previous view. Set the expected depth to zero where motion is unknown.
Bind a nearest sampler. Reserve two sets with six storage buffers, two
combined samplers and two storage images total per frame slot.

```cpp
TemporalResolve taa(device, pipelineCache);
TemporalResolve::Bindings slot;
if (auto s = taa.init(physicalDevice, extent); !s) return s;
if (auto s = taa.bind(slot, pool, sampler, sceneView, motionBuffer, motionBytes,
                       outputImage, outputView); !s) return s;
// After rendering scene color and supplying motion vectors
if (cameraCut) taa.reset();
if (auto s = taa.record(cmd, slot, .9f, .01f); !s) return s;
```

Record and submit frames in sequence. The resolve alternates two internal
history buffers, each eight bytes per pixel. Bilinear history taps outside
the depth tolerance are discarded. A 3 × 3 neighbourhood bounds the blended
color. The first frame after a reset uses current color. Reset if a recorded
frame is discarded. Recreate the pass when the view size changes. The output
returns in shader-read-only layout for a following graphics or compute pass.
