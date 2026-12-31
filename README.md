# cautious-guide

A C++20 game engine.

## Building

Dependencies come from vcpkg (`vcpkg.json`). With `VCPKG_ROOT` set:

```
cmake --preset default
cmake --build build
```

Pass `-DENGINE_BUILD_TESTS=ON` to also build the doctest suite in `tests/`.

## Using it in a game

Add the engine to your project (for example as a git submodule) and include it from your top-level `CMakeLists.txt`:

```cmake
add_subdirectory(external/engine)
target_link_libraries(my_game PRIVATE engine)
```

The engine compiles its own shaders into `ENGINE_SHADER_OUTPUT_DIR` through the `engine_shaders` target. A game can compile extra programs into the same folder with `engine_compile_shaders` from `cmake/shaders.cmake`, listing `ENGINE_SHADER_SOURCE_DIR` among its `SOURCE_DIRS` to reuse the engine's stages. In Release builds the engine loads compiled shaders from `assets/shaders/compiled` next to the executable.

Hooks a game provides at startup:

| Hook | Purpose |
| --- | --- |
| `AudioSystem::set_music_decoder` | Decodes streamed music files into an `audio::MusicStream` |
| `RenderMgr::set_scene_uniforms` / `set_scene_uniform_patch` | The `Scene` uniform block your shaders read, and per-pass adjustments to it |
| `debug::set_debug_views` | Names and handler for the debug menu's view modes |
| `debug::add_component_ui` / `set_layer_names` | Sections for your own component types in the entity window, and names for the collision layers |
| `filesystem().register_file_operator` | Loaders for your own file formats |
| `shaderc::set_precise_math_prefixes` | Shader programs that must be compiled without fast math |
| `net::HttpClient::set_user_agent` | User agent sent with HTTP requests |

## Layout

Each module keeps public headers in `include/` and implementation (plus any private headers) in `src/`, with matching subfolders.

| Target | Folder | What it is |
| --- | --- | --- |
| `engine_core` | `core/` | Integer types, string helpers, math, byte readers/writers, logging, virtual filesystem |
| `engine_platform` | `platform/` | SDL2 window, raw input and the action map |
| `engine_net` | `net/` | ENet transport, packets and an HTTP client |
| `engine` | `engine/` | The engine library |
| `engine_shaderc`, `shaderc` | `tools/shaderc/` | Offline GLSL to SPIR-V / GLSL / MSL shader compiler |
| `EngineTests` | `tests/` | doctest suite |

### engine

| Module | Contents |
| --- | --- |
| `core` | `Engine`, `GameCtrl`, systems, profiler |
| `ecs` | Entities, component pools, views, `World`, `CommandBuffer` |
| `scene` | `Transform`, parent/child hierarchy, world-transform propagation, model rendering system |
| `animation` | Pose data, animator/layer/transition components, animation and pose-follower systems |
| `audio` | Sound clips, spatial voices, music streaming |
| `graphics` | `RenderMgr` (split into resources, compute, post, passes), RHI with OpenGL and Metal backends, materials, textures, render targets, models, glTF loading, primitives, camera |
| `physics` | Physics world, colliders, triangle meshes, narrowphase, contact events, casts, character controller |
| `fx` | Surface painting and GPU particles |
| `capture` | GIF and video recording |
| `debug` | ImGui debug menu and editor widgets |
| `shaders` | The engine's GLSL shader programs |

## Style

Formatting is defined in `.clang-format`. Run `clang-format -i` on changed files before committing. Every header and source includes what it uses, so files don't depend on the precompiled header to compile.
