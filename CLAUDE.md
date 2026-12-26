# Bugdom for Apple TV

Fork of jorio/Bugdom (C17 and C++20, SDL3, CMake). Goal: run on Apple TV 4K.
Read `PORTING_PLAN.md` before starting, work one phase at a time, and tick off tasks there as they finish.

## Decisions
- Renderer: SDL_GPU (Metal). Not OpenGL ES, not raw Metal.
- Keep the OpenGL renderer working behind a CMake switch until SDL_GPU matches it.
- Prove the renderer on macOS before any tvOS work.
- Game controller required. Saves go in NSUserDefaults on tvOS.
- SDL_GPU does not support the tvOS Simulator; test on a real device. The Simulator can still check that the app starts and finds its data.
- On tvOS, embed SDL's ready-made framework instead of building SDL from source.

## Build
- macOS, first build (plain `python3 build.py` fails because Xcode 27.3 rejects the default macOS 10.13 target):
  1. `python3 build.py --dependencies`
  2. `cmake --fresh -G Xcode -S . -B build -DCMAKE_OSX_DEPLOYMENT_TARGET=12.0`
  3. `cmake --build build --config RelWithDebInfo`
- macOS, later builds: step 3 only. Don't rerun plain `build.py`; it wipes `build`.
- SDL_GPU renderer: configure a second folder with `cmake --fresh -G Xcode -S . -B build-gpu -DCMAKE_OSX_DEPLOYMENT_TARGET=12.0 -DRENDERER_SDLGPU=ON`, then `cmake --build build-gpu --config RelWithDebInfo`. Without the option, the build uses OpenGL.
- tvOS: `cmake --fresh -G Xcode -S . -B build-tvos -DCMAKE_SYSTEM_NAME=tvOS -DTVOS_DEVELOPMENT_TEAM=<team ID> -DTVOS_BUNDLE_IDENTIFIER=<bundle ID>`, then `cmake --build build-tvos --config RelWithDebInfo`. Needs `extern/SDL3-tvOS` from `python3 build.py --dependencies`.
- Apple TV interface on the Mac, for testing: configure a third folder, `build-gpu-tv`, like `build-gpu` but with `-DTV_INTERFACE=ON` added. It defines `GAME_TV=1`, which the tvOS build always has. It keeps its saves apart from the regular Mac version's.
- After adding a source file, rerun the `cmake --fresh` step; the automatic reconfigure fails on `SDL3.framework`.
- Clone with `--recurse-submodules`; `extern/Pomme` is a submodule.

## Conventions
- Match the surrounding C style. Keep existing `Render_` function names.
- Do not change gameplay code unless the plan calls for it.
- Guard Mac-only code with `TARGET_OS_OSX`, not just `__APPLE__`.
- The default shell is zsh, which does not split unquoted variables into words. Use arrays or `bash -c`.
- Use Canadian English in docs and comments.

## Licence
CC BY-NC-SA 4.0: non-commercial, keep all original credits, same licence for changes.
