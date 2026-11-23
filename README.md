# cautious-guide

A C++20 game engine.

## Building

Dependencies come from vcpkg (`vcpkg.json`). With `VCPKG_ROOT` set:

```
cmake --preset default
cmake --build build
```

Pass `-DGAMBIT_BUILD_TESTS=ON` to also build the doctest suite in `tests/`.

## Layout

The project is three CMake targets. Each keeps public headers in `include/` and implementation (plus any private headers) in `src/`, with matching subfolders.

| Target | Folder | What it is |
| --- | --- | --- |
| `engine` | `engine/` | Game-agnostic engine library |

### engine

| Module | Contents |
| --- | --- |
| `core` | `Engine`, `GameCtrl`, integer type aliases, string helpers |
| `ecs` | Entities, component pools, views, `World`, `CommandBuffer` |
| `scene` | `Transform`, parent/child hierarchy, world-transform propagation, model rendering system |
| `animation` | Pose data, animator/layer/transition components, animation and pose-follower systems |
| `graphics` | `RenderMgr` (split into resources, compute, post, passes), materials, textures, render targets, models, glTF loading, primitives, camera |
| `physics` | Physics world, colliders, triangle meshes, narrowphase, contact events, casts, character controller |
| `fx` | Ink painting and GPU particles |
| `input` | Raw keyboard/mouse/pad input and the action map |
| `io` | Virtual filesystem and file operators |
| `platform` | SDL2 window and GL context |
| `capture` | GIF and video recording |
| `debug` | ImGui debug menu |
| `math` | Vectors, matrices, quaternions |

## Style

Formatting is defined in `.clang-format`. Run `clang-format -i` on changed files before committing. Every header and source includes what it uses, so files don't depend on the precompiled header to compile.
