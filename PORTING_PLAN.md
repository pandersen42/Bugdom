# Bugdom on Apple TV: porting plan

December 25, 2026

## Recommended approach

Replace Bugdom’s OpenGL renderer with one built on SDL_GPU, prove it on the Mac, then move it to Apple TV. SDL_GPU is SDL3’s own graphics layer and runs on Metal, so one renderer serves both.

- **The graphics work is contained.** Nearly all OpenGL sits behind one 1,182-line file, `src/QD3D/Renderer.c`, in a codebase of about 55,600 lines.
- **OpenGL ES is the weaker route.** SDL 3.2.8, the version Bugdom builds against, switches OpenGL ES off for tvOS in its CMake build.
- **You need a real Apple TV with an A9 chip or newer.** That means any Apple TV 4K. SDL_GPU doesn’t support the tvOS Simulator or the older Apple TV HD (A8).
- **A game controller is required.** The Siri Remote has too few buttons.

## What changes and what stays

The game code (levels, enemies, physics, animation, terrain, sound) stays unchanged. Four layers under it change:

| Layer | Change | Sits on |
| --- | --- | --- |
| Renderer | Same `Render_` calls, new body | SDL_GPU on Metal |
| Input and menus | Controller only, drawn menu cursor | SDL gamepad |
| Saves | Five small files | NSUserDefaults |
| App shell | CMake target, assets, pause on suspend | SDL on UIKit |

### Where the OpenGL lives

This map is from the current `master` commit, `7d7ad99`.

| File | What it does | Action |
| --- | --- | --- |
| `src/QD3D/Renderer.c` | Draw queue, render state, textures, fog, 2D mode | Rewrite the body, keep the function names |
| `src/QD3D/QD3D_Support.c` | One or two directional lights, frame swap, image textures, one debug line | Pass lights to the new renderer; delete the debug line |
| `src/QD3D/Camera.c` | Loads camera matrices, repositions lights | Hand matrices to the renderer |
| `src/Terrain/Terrain.c`, `src/Screens/Infobar.c` | Pass OpenGL pixel formats when loading textures | Swap for a small format enum |
| `src/Terrain/SplineItems.c`, `src/System/Objects.c` | Debug lines only | Compile out |
| `src/System/SDLMaintenance.c` | Debug text and wireframe toggle | Compile out |
| `src/Boot.cpp` | Requests an OpenGL 2.0 window | Create a plain window and a GPU device |

All six `glBegin` blocks are debug drawing, so none of the old immediate-mode code needs porting.

## Key decisions

### Renderer: SDL_GPU

| Option | For | Against |
| --- | --- | --- |
| **SDL_GPU (chosen)** | Plain C, already part of SDL3, same code on Mac and Apple TV | Needs shaders; no tvOS Simulator |
| Raw Metal | Full control, best Xcode tooling | Apple-only; mixes Objective-C into a C codebase |
| OpenGL ES | Closest to the existing code | Off in SDL’s tvOS CMake build; deprecated by Apple |

The [Nanosaur 2 fork](https://github.com/colemancda/Nanosaur2) also uses SDL_GPU, so its renderer and its `docs/metal-renderer-plan.md` are useful references. It is written in Swift, and its Apple build files and renderer plan don’t mention tvOS.

The new renderer has to reproduce these fixed-function features in shaders:

- One or two directional lights plus ambient, calculated per vertex
- Linear distance fog
- Alpha test at 0.4999
- Vertex colours and whole-mesh tint
- Normal and additive blending
- A depth-only pass for transparent meshes

### Input: controller only

SDL reports the Siri Remote as one directional pad and three buttons. Bugdom needs movement plus five actions: jump, kick, morph, buddy attack and pause. The existing gamepad bindings already cover all of these.

### Saves: NSUserDefaults, no iCloud

Apple allows [500 KB of persistent local storage](https://developer.apple.com/library/archive/documentation/General/Conceptual/AppleTV_PG/) through NSUserDefaults. Bugdom writes five small files (preferences, high scores and three save slots), which total under 1 KB. iCloud sync can wait.

## Phases

Phases 1 to 3 happen entirely on the Mac, where you can compare against the original renderer. Phase 3 is the largest.

### 1. Baseline on the Mac

- [x] Fork the repo, clone it with submodules and build with `python3 build.py`
  - Xcode 27.3 rejects the default macOS 10.13 target. Run `python3 build.py --dependencies`, configure with `cmake --fresh -G Xcode -S . -B build -DCMAKE_OSX_DEPLOYMENT_TARGET=12.0`, then run `python3 build.py --build`.
- [x] Capture reference screenshots of every level, the menus and the bonus screen
  - Saved in `reference/opengl/`, with capture notes in its `README.md`.
- [ ] Play one full level with the controller you plan to use

**Done when:** the unmodified game runs and the reference set is saved.

### 2. Isolate OpenGL

- [x] Replace `GLuint` and `GLenum` in shared headers with the game’s own types
  - `renderer.h` defines `RendererTextureName`, `RendererTextureFormat`, and `RendererPixelFormat`; `Renderer.c` maps them to OpenGL.
- [x] Route the direct light and matrix calls in `QD3D_Support.c` and `Camera.c` through new `Render_` functions
  - `Render_SetAmbientLight`, `Render_SetFillLights`, and `Render_SetCameraMatrices`. Light directions may not be unit length, so the SDL_GPU shader must normalize them.
- [x] Compile out the debug lines and wireframe mode
  - Off by default; build with `RENDERER_DEBUG_DRAW=1` to get them back. `F8` still shows the stats and the untextured view.

**Done when:** only `Renderer.c` and window setup mention OpenGL, and screenshots match the reference set.

### 3. Write the SDL_GPU renderer

- [x] Add it as a second file behind a CMake switch, keeping OpenGL for comparison
  - `src/QD3D/RendererGPU.c`, built with `-DRENDERER_SDLGPU=ON`. OpenGL is still the default. Code shared by both renderers is in `RendererCommon.c` and `renderer_internal.h`.
- [x] Get a clear screen, then the title screen, then one textured level
  - Shaders are Metal source inside `RendererGPU.c`; SDL compiles them at launch.
- [x] Convert all textures to 32-bit RGBA on load; the originals include 16-bit and 24-bit formats
- [x] Add lighting, fog, alpha test, blending and the transparent depth pass
- [x] Copy each mesh’s vertex data when it is queued for upload, and upload once per frame
  - `Render_EndFrame` uploads everything, then draws the whole frame in one render pass.
- [x] Build a small cache of pipelines for the blend, depth and culling combinations

Measured on an M2 at 3840x2410: every level runs at about 60 fps, and the GPU needs about 3 ms per frame, even with 4x antialiasing. Antialiasing at 4x raises Metal memory from about 160 MB to 430 MB, so choose the Apple TV setting with that in mind.

**Done when:** every level matches the reference screenshots at a steady 60 fps on the Mac.

### 4. Bring up the tvOS app

- [x] Add SDL3 for tvOS
  - Changed from the original plan: the app embeds the ready-made tvOS framework from SDL’s disk image instead of a static library built from source. `python3 build.py --dependencies` puts it in `extern/SDL3-tvOS/`.
- [x] Add a tvOS branch to `CMakeLists.txt`: arm64 only, no OpenGL, no IOKit, no `mainmenu.nib`
- [x] Limit `InputMacLinearMouse.c` to macOS
- [x] Copy `Data` (65 MB) into the app beside the executable, where `Boot.cpp` already looks
- [x] Add layered app icons and a Top Shelf image
  - In `packaging/tvos/Assets.xcassets`, made from the original icon and the title screen.
- [x] Put SDL’s window in a scene
  - tvOS 27 stops apps built with its SDK that don’t use UIKit scenes, and SDL 3.2.8 doesn’t. `src/System/SceneTVOS.m` handles it.
- [x] Launch it on the Apple TV and check the title screen
  - It runs on an Apple TV 4K. In the Simulator (tvOS 26.5 and 27.2), it starts and finds its data, then stops with a message because SDL_GPU doesn’t run there.

**Done when:** the title screen appears on a real Apple TV.

### 5. Adapt it to the living room

- [x] Store the five save files in NSUserDefaults
  - `src/System/SaveDefaults.m`, under the keys `Bugdom.Prefs`, `Bugdom.HighScores`, and `Bugdom.SaveA` to `Bugdom.SaveC`.
- [x] Draw a menu cursor, since tvOS has no system pointer, or switch the menus to directional selection
  - Both: the thumbstick moves a drawn cursor, and the D-pad jumps to the next item. The code is in `src/System/TV.c`.
- [x] Pause and stop rendering when the app goes to the background
  - A level is paused when you come back.
- [x] Remove the Quit option, windowed mode and display settings
  - On the main menu, the Menu button goes to the Home Screen instead. Level of detail and aspect ratio are still in Settings.
- [x] Show a “connect a controller” screen when none is found, and pause if one disconnects
  - SDL 3.2.8 mistakes some remotes for gamepads, such as an iPhone used as a remote. The game skips any controller without a Y button.
- [x] Keep the on-screen display inside the TV safe area
- [ ] Check all of this on the Apple TV
  - The menus and playing a level with a controller work on the Apple TV. Still to check there: saving, going to the Home Screen and back, disconnecting the controller, and the Menu button. Those have been tested only in the Simulator, with a simulated controller and a test helper that skips SDL_GPU’s hardware check.

**Done when:** you can start, save, quit to the Home Screen and resume with only a controller.

### 6. Test and release

- [ ] Play all levels from start to finish on the Apple TV
- [ ] Check frame rate in the busiest levels at 1080p and 4K
  - Settings has a “Frame rate” display. The game also records every level’s frame rate, including its slowest second and where that happened (`src/System/FrameStats.c`). `tools/framestats.py` prints the records.
- [x] Add a “Thumbstick sensitivity” setting, Normal or Gentle
  - A deliberate gameplay change, in the Apple TV interface only. Normal is the default, and plays exactly as before.
  - With Gentle, how far the thumbstick is pushed sets the top speed: a light push walks at 105 units a second instead of building up to 700. The camera, the ball, and the rides are calmer too, and a full push is as fast as before. The curve is in `GetGameThumbStickVector` (`src/System/Input.c`), and the speed limit is in `DoPlayerMovementAndCollision` (`src/Player/Player_Control.c`).
  - Measured on a Mac with a simulated controller. Still to try with a real one.
- [ ] Publish the source changes and offer the renderer upstream
  - Release: the source on GitHub, and the app on my own Apple TV. No App Store or TestFlight.
  - `README.md` and `BUILD.md` cover the Apple TV version. Still to do: merge the phases into `master`, and ask before opening a pull request to jorio/Bugdom.

**Done when:** a full playthrough finishes without a crash or lost save.

## Risks

| Risk | Why it matters | Response |
| --- | --- | --- |
| Reflections drawn with the wrong texture coordinates | All reflective meshes share one buffer, `gEnvMapUVs`, that is overwritten for each mesh | Copy it for each mesh as it is processed |
| Uploads during drawing | The game flushes its draw queue at least twice a frame, but SDL_GPU can’t upload inside a render pass | Record all draws, upload once, then render |
| Image upside down or depth clipped | OpenGL and SDL_GPU use different depth ranges and viewport origins | Correct it in one projection function |
| Saves disappear | tvOS can clear the cache folder that SDL offers for saves | Use NSUserDefaults from the first tvOS build |
| Hard-to-debug tvOS failures | There is no Simulator support | Finish the renderer on the Mac first |

## Licence and distribution

The [Bugdom port](https://github.com/jorio/Bugdom) is licensed under CC BY-NC-SA 4.0. You can share a modified version non-commercially, with credit, under the same licence. This is a plain reading, not legal advice.

- **Your own Apple TV:** a free Apple account works, but the app [expires after 7 days](https://developer.apple.com/support/compare-memberships/cn/) and must be reinstalled from Xcode. A paid developer membership avoids the weekly reinstall.
- **Source on GitHub:** fine under the licence. Keep the original credits for Pangea Software, Toucan Studio (art), Mike Beckett (music) and Iliyas Jorio.
- **App Store or TestFlight:** get written permission from Pangea first. Bugdom is a registered trademark, and Apple’s terms may conflict with the licence. Ask before phase 6, since a “no” changes how you release it.
- **Controller rule:** Apple has let tvOS games [require a controller since 2016](https://gamedeveloper.com/production/siri-remote-support-no-longer-mandatory-as-apple-changes-tvos-dev-rules). Check the current App Review Guidelines before submitting.

## Sources

Code findings come from reading [Bugdom](https://github.com/jorio/Bugdom), [SDL 3.2.8](https://github.com/libsdl-org/SDL) and the [Nanosaur 2 fork](https://github.com/colemancda/Nanosaur2). Nothing has been built or run yet.
