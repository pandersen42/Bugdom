//
// framestats.h
//

#pragma once

#if GAME_TV

extern Byte gShowFrameRate;

void InitFrameStats(void);
void SaveFrameRateSetting(void);
void UpdateFrameRateDisplay(void);			// call once per frame

void BeginFrameStats(void);					// call when a level starts
void UpdateFrameStats(void);				// call once per frame in a level
void SkipFrameStats(void);					// call after a pause, so that it isn't mistaken for a slow frame
void SaveFrameStats(void);
void EndFrameStats(void);

#endif
