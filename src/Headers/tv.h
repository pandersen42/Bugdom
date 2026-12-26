//
// tv.h
//
// GAME_TV is 1 in the tvOS app, and in a macOS build configured with -DTV_INTERFACE=ON.
//

#pragma once

#ifndef GAME_TV
	#define GAME_TV 0
#endif

// Apple asks tvOS apps to keep 60 points clear at the top and bottom of a 1920x1080 screen, and
// 80 points at the sides. In the game's 640x480 coordinates, both come to 27 units.
#if GAME_TV
	#define TV_MARGIN 27
#else
	#define TV_MARGIN 0
#endif

#if GAME_TV

void InitTVInput(void);						// call before initializing SDL
void DoTVMaintenance(void);					// call after pumping SDL events
bool ShouldPauseForTV(void);

void SetMenuButtonGoesHome(bool goesHome);
bool DoesMenuButtonGoHome(void);

void DoConnectControllerScreen(void);

void SnapAnalogCursor(int32_t pickID);
void SubmitAnalogCursor(void);

extern Byte gGentleThumbsticks;				// if set, small movements of the thumbsticks have less effect
void SaveThumbstickSetting(void);

#endif
