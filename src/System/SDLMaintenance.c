// SDL 3 MAINTENANCE.C
// (C) 2025 Iliyas Jorio
// This file is part of Bugdom. https://github.com/jorio/bugdom

#include "game.h"

char					gTypedAsciiKey = '\0';

static const uint32_t	kDebugTextUpdateInterval = 0;//50;
static uint32_t			gDebugTextFrameAccumulator = 0;
static uint32_t			gDebugTextLastUpdatedAt = 0;
static char				gDebugTextBuffer[1024];

static void UpdateDebugStats(void)
{
	uint32_t ticksNow = SDL_GetTicks();
	uint32_t ticksElapsed = ticksNow - gDebugTextLastUpdatedAt;
	if (ticksElapsed >= kDebugTextUpdateInterval)
	{
		float fps;
		if (kDebugTextUpdateInterval == 0)
			fps = gFramesPerSecond;
		else
			fps = 1000.0f * gDebugTextFrameAccumulator / (float)ticksElapsed;

		const char* debugModeName = "???";
		switch (gDebugMode)
		{
			case DEBUG_MODE_STATS: debugModeName = ""; break;
#if RENDERER_DEBUG_DRAW
			case DEBUG_MODE_BOXES: debugModeName = "show collisions"; break;
			case DEBUG_MODE_SPLINES: debugModeName = "show splines"; break;
#endif
		}

		SDL_snprintf(
				gDebugTextBuffer, sizeof(gDebugTextBuffer),
				"fps: %d\ntris: %d\nmeshes: %d+%d\ntiles: %ld/%ld%s\nnodes: %d\nheap: %dK, %dp\n\nx: %d\nz: %d\ny: %.3f %s%s\n%s\n%s\n\n\n\n\n\n\n\n\n"
				"Bugdom %s - SDL %s\n%s @ %dx%d",
				(int)roundf(fps),
				gRenderStats.triangles,
				gRenderStats.meshesPass1,
				gRenderStats.meshesPass2,
				gSupertileBudget - gNumFreeSupertiles,
				gSupertileBudget,
				gSuperTileMemoryListExists ? "" : " (no terrain)",
				gNumObjNodes,
				(int)(Pomme_GetHeapSize() / 1024),
				(int)Pomme_GetNumAllocs(),
				(int)(gPlayerObj? gPlayerObj->Coord.x: 0),
				(int)(gPlayerObj? gPlayerObj->Coord.z: 0),
				gPlayerObj? gPlayerObj->Coord.y: 0,
				(gPlayerObj && gPlayerObj->StatusBits & STATUS_BIT_ONGROUND)? "G" : "",
				(gPlayerObj && gPlayerObj->MPlatform)? "M" : "",
				debugModeName,
				gLiquidCheat ? "Liquid cheat ON" : "",
				GAME_VERSION,
				SDL_GetRevision(),
				Render_GetInfoString(),
				gWindowWidth,
				gWindowHeight
		);
		QD3D_UpdateDebugTextMesh(gDebugTextBuffer);
		gDebugTextFrameAccumulator = 0;
		gDebugTextLastUpdatedAt = ticksNow;
	}
	gDebugTextFrameAccumulator++;
}

void DoSDLMaintenance(void)
{
	switch (gDebugMode)
	{
		case DEBUG_MODE_OFF:
		case DEBUG_MODE_NOTEXTURES:
#if RENDERER_DEBUG_DRAW
		case DEBUG_MODE_WIREFRAME:
#endif
			break;
		default:
			UpdateDebugStats();
			break;
	}

	// Reset these on every new frame
	gTypedAsciiKey = '\0';

	SDL_Event event;
	while (SDL_PollEvent(&event))
	{
		switch (event.type)
		{
			case SDL_EVENT_QUIT:
			case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
				CleanQuit();
				return;

			case SDL_EVENT_WINDOW_FOCUS_LOST:
				// On Mac, always restore system mouse accel if cmd-tabbing away from the game
				SetMacLinearMouse(0);
				break;

			case SDL_EVENT_WINDOW_FOCUS_GAINED:
				// On Mac, kill mouse accel when focus is regained only if the game has captured the mouse
				if (SDL_GetWindowRelativeMouseMode(gSDLWindow))
					SetMacLinearMouse(1);
				break;

			case SDL_EVENT_TEXT_INPUT:
				// The text event gives us UTF-8. Use the key only if it's a printable ASCII character.
				if (event.text.text[0] >= ' ' && event.text.text[0] <= '~')
					gTypedAsciiKey = event.text.text[0];
				break;

			case SDL_EVENT_MOUSE_MOTION:
				if (!gEatMouse)
					MouseSmoothing_OnMouseMotion(&event.motion);
				break;

			case SDL_EVENT_GAMEPAD_ADDED:
				TryOpenGamepad(false);
				break;

			case SDL_EVENT_GAMEPAD_REMOVED:
				OnJoystickRemoved(event.gdevice.which);
				break;
		}
	}

#if GAME_TV
	DoTVMaintenance();
	UpdateFrameRateDisplay();
#endif

	// Ensure the clipping pane gets resized properly after switching in or out of fullscreen mode
	int width, height;
	SDL_GetWindowSizeInPixels(gSDLWindow, &width, &height);
	QD3D_OnWindowResized(width, height);

	if (GetNewKeyState_SDL(SDL_SCANCODE_F8))
	{
		gDebugMode++;
		gDebugMode %= NUM_DEBUG_MODES;
		gDebugTextLastUpdatedAt = 0;
		QD3D_UpdateDebugTextMesh(NULL);

#if RENDERER_DEBUG_DRAW
		Render_SetWireframe(gDebugMode == DEBUG_MODE_WIREFRAME);
#endif
	}
}
