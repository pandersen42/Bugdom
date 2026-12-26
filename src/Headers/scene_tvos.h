//
// scene_tvos.h
//
// Objective-C code can't include game.h, because Pomme's types clash with Apple's.
//

#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>

#ifdef __cplusplus
extern "C" {
#endif

bool AttachWindowToScene(SDL_Window* window);

bool DoesMenuButtonGoHome(void);		// in TV.c

#ifdef __cplusplus
}
#endif
