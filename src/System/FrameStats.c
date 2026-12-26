// FRAME STATS.C
// Shows the frame rate on TV, and records it for every level played.
// This file is part of Bugdom. https://github.com/jorio/bugdom
//
// The records are kept in NSUserDefaults with the saved games. To read them, copy the app's
// preferences file from the Apple TV and pass it to tools/framestats.py.


/****************************/
/*    EXTERNALS             */
/****************************/

#include "game.h"

#if GAME_TV

#include "savedefaults.h"


/****************************/
/*    CONSTANTS             */
/****************************/

// If you change the structs or buckets below, change the version, and update tools/framestats.py.
#define FRAME_STATS_VERSION		1
#define MAX_RECORDS				32
#define NUM_BUCKETS				7

#define DISPLAY_INTERVAL		0.5f			// seconds

static const float kBucketMaxMs[NUM_BUCKETS-1] = { 17.5f, 21, 26, 34, 51, 101 };

typedef struct
{
	uint32_t	startTime;						// Unix time
	uint32_t	level;							// 0 = first level
	uint32_t	width;							// in pixels
	uint32_t	height;
	float		refreshRate;
	uint32_t	antialiasingLevel;
	uint32_t	lowDetail;
	uint32_t	numFrames;
	float		seconds;
	float		worstMs;
	uint32_t	buckets[NUM_BUCKETS];			// number of frames that took up to so many ms
	float		slowestFPS;						// average over the slowest second
	int32_t		slowestX;						// where the player was at the time
	int32_t		slowestZ;
} FrameStatsRecord;

typedef struct
{
	uint32_t			version;
	uint32_t			numRecordsEver;			// the oldest records are overwritten
	FrameStatsRecord	records[MAX_RECORDS];
} FrameStatsLog;

_Static_assert(sizeof(FrameStatsRecord) == 80, "update tools/framestats.py");


/**********************/
/*     VARIABLES      */
/**********************/

Byte gShowFrameRate = false;

static FrameStatsLog		gLog;
static FrameStatsRecord*	gRecord = NULL;		// for the current level

static uint64_t	gPrevFrameTime = 0;				// 0: don't count the next frame
static float	gSecondElapsed = 0;
static int		gSecondFrames = 0;


/****************** INIT FRAME STATS **********************/

void InitFrameStats(void)
{
	if (!SaveDefaults_Read("ShowFrameRate", &gShowFrameRate, sizeof(gShowFrameRate)))
		gShowFrameRate = false;

	if (!SaveDefaults_Read("FrameStats", &gLog, sizeof(gLog)) || gLog.version != FRAME_STATS_VERSION)
	{
		SDL_zero(gLog);
		gLog.version = FRAME_STATS_VERSION;
	}
}

void SaveFrameRateSetting(void)
{
	SaveDefaults_Write("ShowFrameRate", &gShowFrameRate, sizeof(gShowFrameRate));
}

/****************** UPDATE FRAME RATE DISPLAY **********************/

void UpdateFrameRateDisplay(void)
{
	static uint64_t startTime = 0;
	static uint64_t prevTime = 0;
	static uint64_t worstFrame = 0;
	static int numFrames = 0;
	static bool isShown = false;

	if (gDebugMode != DEBUG_MODE_OFF)			// the debug stats use the same text mesh
		return;

	if (!gShowFrameRate)
	{
		if (isShown)
			QD3D_UpdateDebugTextMesh(NULL);
		isShown = false;
		startTime = 0;
		return;
	}

	uint64_t now = SDL_GetTicksNS();

	if (startTime == 0)
	{
		startTime = prevTime = now;
		worstFrame = 0;
		numFrames = 0;
		return;
	}

	numFrames++;
	worstFrame = SDL_max(worstFrame, now - prevTime);
	prevTime = now;

	float elapsed = (now - startTime) / 1e9f;
	if (elapsed >= DISPLAY_INTERVAL)
	{
		char text[64];
		SDL_snprintf(text, sizeof(text), "%d fps   slowest frame: %d ms   %dx%d",
				(int) roundf(numFrames / elapsed),
				(int) roundf(worstFrame / 1e6f),
				gWindowWidth, gWindowHeight);
		QD3D_UpdateDebugTextMesh(text);
		isShown = true;

		startTime = now;
		worstFrame = 0;
		numFrames = 0;
	}
}

/****************** RECORD A LEVEL **********************/

void BeginFrameStats(void)
{
	gRecord = &gLog.records[gLog.numRecordsEver % MAX_RECORDS];
	gLog.numRecordsEver++;

	SDL_Time now = 0;
	SDL_GetCurrentTime(&now);

	const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(gSDLWindow));

	SDL_zerop(gRecord);
	gRecord->startTime			= (uint32_t) SDL_NS_TO_SECONDS(now);
	gRecord->level				= gRealLevel;
	gRecord->width				= gWindowWidth;
	gRecord->height				= gWindowHeight;
	gRecord->refreshRate		= mode ? mode->refresh_rate : 0;
	gRecord->antialiasingLevel	= gCurrentAntialiasingLevel;
	gRecord->lowDetail			= gGamePrefs.lowDetail;

	SkipFrameStats();
}

void UpdateFrameStats(void)
{
	if (!gRecord)
		return;

	uint64_t now = SDL_GetTicksNS();
	uint64_t prev = gPrevFrameTime;
	gPrevFrameTime = now;

	if (prev == 0)
		return;

	float ms = (now - prev) / 1e6f;

	int bucket = 0;
	while (bucket < NUM_BUCKETS-1 && ms > kBucketMaxMs[bucket])
		bucket++;

	gRecord->buckets[bucket]++;
	gRecord->numFrames++;
	gRecord->seconds += ms / 1000;
	gRecord->worstMs = SDL_max(gRecord->worstMs, ms);

			/* FIND SLOWEST SECOND */

	gSecondElapsed += ms / 1000;
	gSecondFrames++;

	if (gSecondElapsed >= 1)
	{
		float fps = gSecondFrames / gSecondElapsed;
		if (gRecord->slowestFPS == 0 || fps < gRecord->slowestFPS)
		{
			gRecord->slowestFPS = fps;
			gRecord->slowestX = gPlayerObj ? (int32_t) gPlayerObj->Coord.x : 0;
			gRecord->slowestZ = gPlayerObj ? (int32_t) gPlayerObj->Coord.z : 0;
		}
		gSecondElapsed = 0;
		gSecondFrames = 0;
	}
}

void SkipFrameStats(void)
{
	gPrevFrameTime = 0;
	gSecondElapsed = 0;
	gSecondFrames = 0;
}

void SaveFrameStats(void)
{
	if (gRecord)
		SaveDefaults_Write("FrameStats", &gLog, sizeof(gLog));
}

void EndFrameStats(void)
{
	SaveFrameStats();
	gRecord = NULL;
}

#endif // GAME_TV
