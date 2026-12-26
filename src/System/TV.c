// TV.C
// Living room support: menu cursor, Siri Remote, background, and missing controllers.
// This file is part of Bugdom. https://github.com/jorio/bugdom


/****************************/
/*    EXTERNALS             */
/****************************/

#include "game.h"

#if GAME_TV

#include "savedefaults.h"


/****************************/
/*    CONSTANTS             */
/****************************/

#define CURSOR_SCALE		1.6f
#define CURSOR_OUTLINE		1.3f
#define NUM_OUTLINE_COPIES	8


/**********************/
/*     VARIABLES      */
/**********************/

static bool gInBackground = false;
static bool gPauseAfterBackground = false;

static bool gMenuButtonGoesHome = false;

Byte gGentleThumbsticks = false;

static struct
{
	TQ3Point2D pos;			// in pixels
	bool visible;
	int32_t snappedPick;	// the cursor follows this item until the player moves the thumbstick (-1: none)
} gCursor = { .snappedPick = -1 };

static TQ3TriMeshData* gCursorMesh = NULL;


#pragma mark -

/****************************/
/*    BACKGROUND            */
/****************************/

static bool SDLCALL WatchAppEvents(void* userdata, SDL_Event* event)
{
	(void) userdata;

	switch (event->type)
	{
		case SDL_EVENT_WILL_ENTER_BACKGROUND:
		case SDL_EVENT_DID_ENTER_BACKGROUND:
			gInBackground = true;
			break;

		case SDL_EVENT_DID_ENTER_FOREGROUND:
			gInBackground = false;
			break;
	}

	return true;
}

void InitTVInput(void)
{
	// Make the Siri Remote send key presses, so it's never mistaken for a game controller
	SDL_SetHint(SDL_HINT_TV_REMOTE_AS_JOYSTICK, "0");

	// Don't turn swipes on the remote into mouse clicks
	SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");

	// Notice if the player lets go of the thumbstick while we're in the background
	SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");

	SDL_AddEventWatch(WatchAppEvents, NULL);

	if (!SaveDefaults_Read("GentleThumbsticks", &gGentleThumbsticks, sizeof(gGentleThumbsticks)))
		gGentleThumbsticks = false;

	InitFrameStats();
}

void SaveThumbstickSetting(void)
{
	SaveDefaults_Write("GentleThumbsticks", &gGentleThumbsticks, sizeof(gGentleThumbsticks));
}

/***************** DO TV MAINTENANCE *****************/
//
// If the app went to the background, this doesn't return until it's back.
// Metal doesn't let apps draw while they're in the background.
//

void DoTVMaintenance(void)
{
		/* LET TVOS SEE THE REMOTE'S BUTTONS IF WE NEED IT TO */
		//
		// While this is off, only the game sees the controller. While it's on, tvOS turns the
		// remote's (and the controller's) buttons into key presses, and Menu may go to the Home Screen.
		//

	static int prevUIEvents = -1;
	int uiEvents = gMenuButtonGoesHome || !gSDLGamepad;
	if (uiEvents != prevUIEvents)
	{
		SDL_SetHint(SDL_HINT_APPLE_TV_CONTROLLER_UI_EVENTS, uiEvents ? "1" : "0");
		prevUIEvents = uiEvents;
	}

		/* WAIT WHILE IN BACKGROUND */

	if (!gInBackground)
		return;

	bool pauseSound = !gIsGamePaused;		// if the game is paused, so is the sound

	if (pauseSound)
		PauseAllChannels(true);

	SaveFrameStats();

	while (gInBackground && !SDL_HasEvent(SDL_EVENT_QUIT))
	{
		SDL_PumpEvents();
		SDL_Delay(20);
	}

	if (pauseSound)
		PauseAllChannels(false);

	gPauseAfterBackground = true;

	SkipFrameStats();
	ResetInputState();
}

/***************** SHOULD PAUSE FOR TV *****************/
//
// Returns true if the app has just come back from the background, or if there's no controller.
//

bool ShouldPauseForTV(void)
{
	bool shouldPause = gPauseAfterBackground || !gSDLGamepad;
	gPauseAfterBackground = false;
	return shouldPause;
}


#pragma mark -

/****************************/
/*    MENU BUTTON           */
/****************************/
//
// At the top level of an app, the Menu button (or B on a controller) must go to the Home Screen.
//

void SetMenuButtonGoesHome(bool goesHome)
{
	gMenuButtonGoesHome = goesHome;
}

bool DoesMenuButtonGoHome(void)
{
	return gMenuButtonGoesHome;
}


#pragma mark -

/****************************/
/*    MISSING CONTROLLER    */
/****************************/

void DoConnectControllerScreen(void)
{
	if (gSDLGamepad)
		return;

	SetupUIStuff(kUIBackground_Cyclorama);
	ShutdownAnalogCursor();

	TextMeshDef tmd;
	TextMesh_FillDef(&tmd);
	tmd.align = TEXTMESH_ALIGN_CENTER;
	tmd.coord.y = 40;
	tmd.scale = 0.5f;
	tmd.color = TQ3ColorRGBA_FromInt(0xbee000ff);
	TextMesh_Create(&tmd, "Connect a controller");

	tmd.coord.y = 0;
	tmd.scale = 0.25f;
	tmd.color = TQ3ColorRGBA_FromInt(0xffffffff);
	TextMesh_Create(&tmd, "Bugdom needs a game controller.");
	tmd.coord.y -= 20;
	TextMesh_Create(&tmd, "To pair one, go to Settings > Remotes and Devices > Bluetooth.");

	SetMenuButtonGoesHome(true);
	QD3D_CalcFramesPerSecond();

	while (!gSDLGamepad)
	{
		UpdateInput();
		MoveObjects();
		QD3D_DrawScene(gGameViewInfoPtr, DrawObjects);
		QD3D_CalcFramesPerSecond();
		DoSDLMaintenance();
	}

	SetMenuButtonGoesHome(false);
	CleanupUIStuff();
}


#pragma mark -

/****************************/
/*    MENU CURSOR           */
/****************************/
//
// These replace the mouse cursor routines in Input.c.
// The thumbstick moves the cursor freely; the D-pad jumps to the next item in that direction.
//

void InitAnalogCursor(void)
{
	gCursor.pos = (TQ3Point2D) { gWindowWidth * .5f, gWindowHeight * .5f };
	gCursor.visible = false;
	gCursor.snappedPick = -1;
}

void ShutdownAnalogCursor(void)
{
	gCursor.visible = false;
}

void SnapAnalogCursor(int32_t pickID)
{
	gCursor.snappedPick = pickID;
}

bool MoveAnalogCursor(int* outMouseX, int* outMouseY)
{
	bool didMove = false;

			/* MOVE FREELY WITH THUMBSTICK */

	TQ3Vector2D thumbstick = GetThumbStickVector(false);

	if (thumbstick.x != 0 || thumbstick.y != 0)
	{
		float speed = 300 * gFramesPerSecondFrac * gWindowHeight / 480.0f;

		float margin = TV_MARGIN * gWindowHeight / 480.0f;		// TVs may hide the edges of the picture

		gCursor.pos.x = SDL_clamp(gCursor.pos.x + thumbstick.x * speed, margin, gWindowWidth-1 - margin);
		gCursor.pos.y = SDL_clamp(gCursor.pos.y + thumbstick.y * speed, margin, gWindowHeight-1 - margin);
		gCursor.snappedPick = -1;
		didMove = true;
	}

			/* JUMP TO NEXT ITEM WITH D-PAD OR SIRI REMOTE */

	int dx = GetNewKeyState(kKey_Right) - GetNewKeyState(kKey_Left);
	int dy = GetNewKeyState(kKey_Backward) - GetNewKeyState(kKey_Forward);

	if (dx != 0 || dy != 0)
	{
		int32_t nextPick;
		if (FindPickInDirection(gCursor.pos, dx, dy, &nextPick))
			gCursor.snappedPick = nextPick;
		didMove = true;
	}

			/* FOLLOW THE ITEM (IT MAY BE MOVING) */

	if (gCursor.snappedPick >= 0 && !GetPickPosition(gCursor.snappedPick, &gCursor.pos))
		gCursor.snappedPick = -1;

	gCursor.visible = true;

	if (outMouseX)
		*outMouseX = (int) gCursor.pos.x;

	if (outMouseY)
		*outMouseY = (int) gCursor.pos.y;

	return didMove;
}

bool IsAnalogCursorClicked(void)
{
	return GetNewKeyState(kKey_UI_PadConfirm) || GetNewKeyState(kKey_UI_Confirm);
}

/***************** SUBMIT ANALOG CURSOR *****************/
//
// Must be in 640x480 2D mode.
//

static TQ3TriMeshData* MakeCursorMesh(void)
{
	static const TQ3Point3D points[7] =
	{
		{ 0.0f,  0.0f, 0},		// tip
		{ 0.0f, 17.0f, 0},		// bottom of left edge
		{ 4.0f, 13.3f, 0},		// inner corner
		{12.0f, 12.0f, 0},		// end of right edge
		{ 7.2f, 12.8f, 0},		// tail
		{10.0f, 19.0f, 0},
		{ 6.8f, 20.4f, 0},
	};

	static const uint8_t triangles[4][3] = { {0,1,2}, {0,2,3}, {2,6,5}, {2,5,4} };

	TQ3TriMeshData* mesh = Q3TriMeshData_New(4, 7, kQ3TriMeshDataFeatureNone);
	mesh->texturingMode = kQ3TexturingModeOff;

	for (int i = 0; i < 7; i++)
		mesh->points[i] = points[i];

	for (int i = 0; i < 4; i++)
		for (int j = 0; j < 3; j++)
			mesh->triangles[i].pointIndices[j] = triangles[i][j];

	return mesh;
}

void SubmitAnalogCursor(void)
{
	// Static because matrices must survive beyond this call
	static TQ3Matrix4x4 matrices[NUM_OUTLINE_COPIES + 1];
	static RenderModifiers outlineMods;
	static RenderModifiers arrowMods;

	if (!gCursor.visible)
		return;

	if (!gCursorMesh)
		gCursorMesh = MakeCursorMesh();

	outlineMods = kDefaultRenderMods_Pillarbox;
	outlineMods.drawOrder = kDefaultRenderMods_UI.drawOrder + 1;
	arrowMods = outlineMods;
	arrowMods.drawOrder++;
	arrowMods.diffuseColor = (TQ3ColorRGBA) { 1, 1, 1, 1 };

			/* CONVERT PIXELS TO 640X480 */

	Rect noClip = { 0, 0, 0, 0 };
	TQ3Area area = Render_GetAdjustedViewportRect(noClip, GAME_VIEW_WIDTH, GAME_VIEW_HEIGHT);
	float unitX = GAME_VIEW_WIDTH / (area.max.x - area.min.x);		// units per pixel
	float unitY = GAME_VIEW_HEIGHT / (area.max.y - area.min.y);

	float x = (gCursor.pos.x - area.min.x) * unitX;
	float y = (gCursor.pos.y - area.min.y) * unitY;
	float squeeze = unitX / unitY;									// 640x480 is stretched to fill the screen

			/* DRAW BLACK OUTLINE, THEN WHITE ARROW */

	for (int i = 0; i <= NUM_OUTLINE_COPIES; i++)
	{
		bool isOutline = i < NUM_OUTLINE_COPIES;
		float radius = isOutline ? CURSOR_OUTLINE : 0;
		float angle = i * PI2 / NUM_OUTLINE_COPIES;

		Q3Matrix4x4_SetScale(&matrices[i], CURSOR_SCALE * squeeze, CURSOR_SCALE, 1);
		matrices[i].value[3][0] = x + radius * cosf(angle) * squeeze;
		matrices[i].value[3][1] = y + radius * sinf(angle);

		Render_SubmitMesh(gCursorMesh, &matrices[i], isOutline ? &outlineMods : &arrowMods, &kQ3Point3D_Zero);
	}
}

#endif // GAME_TV
