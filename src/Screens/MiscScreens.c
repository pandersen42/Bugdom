/****************************/
/*   	MISCSCREENS.C	    */
/* By Brian Greenstone      */
/* (c)1999 Pangea Software  */
/* (c)2022 Iliyas Jorio     */
/****************************/


/****************************/
/*    EXTERNALS             */
/****************************/

#include "game.h"


/****************************/
/*    PROTOTYPES            */
/****************************/

static void MovePangeaLogoPart(ObjNode *theNode);
static void MoveLogoBG(ObjNode *theNode);



/****************************/
/*    CONSTANTS             */
/****************************/

#define NUM_PAUSE_TEXTURES 4


/*********************/
/*    VARIABLES      */
/*********************/

TQ3TriMeshData* gPauseQuad = nil;

#if GAME_TV
static TQ3TriMeshData* gNoControllerMesh = nil;
static TQ3TriMeshData* gSaveReminderMesh = nil;
#endif



/****************** ADJUST CAMERA WHILE PAUSED **********************/

static void CheckPauseCameraKeys(void)
{
	const float fadeSpeed = 3.0f;
	const float pauseDelay = -10 * fadeSpeed;

	if (GetKeyState(kKey_SwivelCameraLeft))
	{
		gPauseQuad->diffuseColor.a = pauseDelay;
		gCameraControlDelta.x -= 2.0f;
	}
	else if (GetKeyState(kKey_SwivelCameraRight))
	{
		gPauseQuad->diffuseColor.a = pauseDelay;
		gCameraControlDelta.x += 2.0f;
	}

	if (GetKeyState(kKey_ZoomIn))
	{
		gPauseQuad->diffuseColor.a = pauseDelay;
	}
	else if (GetKeyState(kKey_ZoomOut))
	{
		gPauseQuad->diffuseColor.a = pauseDelay;
	}

	if (gPauseQuad->diffuseColor.a < 1)
	{
		UpdateCamera();
		if (gCyclorama && gCyclorama->MoveCall)
			gCyclorama->MoveCall(gCyclorama);
		gPauseQuad->diffuseColor.a += gFramesPerSecondFrac * fadeSpeed;
		if (gPauseQuad->diffuseColor.a > 1.0f)
			gPauseQuad->diffuseColor.a = 1.0f;
	}
}


#if GAME_TV

/****************** CUT "EXIT PROGRAM" OUT OF PAUSE SIGN **********************/
//
// Apps don't quit on their own on tvOS. Draw the sign as two pieces, without the strip that has the last option.
//

static TQ3TriMeshData* MakePauseQuadsForTV(float xs, float ys)
{
	const float cutTop		= 0.755f;			// in texture coordinates
	const float cutBottom	= 0.915f;
	const float top			= ys * (1 - (cutBottom - cutTop));
	const float seam		= top - 2*ys * cutTop;

	TQ3TriMeshData* mesh = MakeQuadMesh(2, 1.0f, 1.0f);

	for (int i = 0; i < 2; i++)
	{
		float yTop		= i == 0 ? top : seam;
		float yBottom	= i == 0 ? seam : -top;
		float vTop		= i == 0 ? 0 : cutBottom;
		float vBottom	= i == 0 ? cutTop : 1;

		mesh->points[i*4 + 0] = (TQ3Point3D) { -xs, yBottom, 0 };
		mesh->points[i*4 + 1] = (TQ3Point3D) { +xs, yBottom, 0 };
		mesh->points[i*4 + 2] = (TQ3Point3D) { +xs, yTop, 0 };
		mesh->points[i*4 + 3] = (TQ3Point3D) { -xs, yTop, 0 };

		mesh->vertexUVs[i*4 + 0].v = mesh->vertexUVs[i*4 + 1].v = vBottom;
		mesh->vertexUVs[i*4 + 2].v = mesh->vertexUVs[i*4 + 3].v = vTop;
	}

	return mesh;
}

/****************** MESSAGES BELOW PAUSE SIGN **********************/

static void MakePauseMessageMeshes(void)
{
	TextMeshDef tmd;
	TextMesh_FillDef(&tmd);
	tmd.align = TEXTMESH_ALIGN_CENTER;

	gNoControllerMesh = TextMesh_CreateMesh(&tmd, "Connect a controller to resume");
	gNoControllerMesh->diffuseColor = TQ3ColorRGBA_FromInt(0xbee000ff);

	if (gRealLevel < LEVEL_NUM_ANTKING)			// the game doesn't offer to save after the last level
		gSaveReminderMesh = TextMesh_CreateMesh(&tmd, "You can save when you finish a level");
}

#endif

/****************** SUBMIT PAUSE OVERLAY **********************/
//
// Must be in 2D mode with normalized coordinates.
//

void SubmitPauseOverlay(void)
{
	if (!gPauseQuad)
		return;

	Render_SubmitMesh(gPauseQuad, NULL, &kDefaultRenderMods_UI, &kQ3Point3D_Zero);

#if GAME_TV
	TQ3TriMeshData* message = gSDLGamepad ? gSaveReminderMesh : gNoControllerMesh;
	if (message)
	{
		// Static because matrix must survive beyond this call
		static TQ3Matrix4x4 m;
		float scale = gSDLGamepad ? .003f : .004f;
		Q3Matrix4x4_SetScale(&m, scale, scale, 1);
		m.value[3][1] = -.6f;

		if (gSDLGamepad)						// fade with the sign when moving the camera
			message->diffuseColor.a = SDL_clamp(gPauseQuad->diffuseColor.a, 0, 1);

		Render_SubmitMesh(message, &m, &kDefaultRenderMods_UI, &kQ3Point3D_Zero);
	}
#endif
}


/************************ DO PAUSED ******************************/

void DoPaused(void)
{
enum
{
	kPauseChoice_Resume,
	kPauseChoice_Bail,
	kPauseChoice_Quit,
	kPauseChoice_Null,
};

float		dummy;
const float imageAspectRatio = 200.0f/152.0f;
int curState = kPauseChoice_Resume;


	PauseAllChannels(true);

	SDL_ShowCursor();

	gGammaFadeFactor = 1.0f;
	
	gIsGamePaused = true;

			/* PRELOAD TEXTURES */

	RendererTextureName textures[NUM_PAUSE_TEXTURES];
	int loadFlags = kRendererTextureFlags_ClampBoth;
#if OSXPPC
	loadFlags |= kRendererTextureFlags_ForcePOT;
#endif
	for (int i = 0; i < NUM_PAUSE_TEXTURES; i++)
		textures[i] = QD3D_LoadTextureFile(1500+i, loadFlags);

			/* CREATE MESH */

	GAME_ASSERT_MESSAGE(!gPauseQuad, "Pause quad already created!");

#if GAME_TV
	float xs = .6f;									// larger than on a computer, to be readable from the couch
	float ys = xs/imageAspectRatio;

	gPauseQuad = MakePauseQuadsForTV(xs, ys);
	MakePauseMessageMeshes();
#else
	gPauseQuad = MakeQuadMesh(1, 1.0f, 1.0f);
#endif
	gPauseQuad->hasVertexNormals = false;
	gPauseQuad->texturingMode = kQ3TexturingModeAlphaBlend;
	gPauseQuad->glTextureName = textures[curState];		// resume
	gPauseQuad->diffuseColor = (TQ3ColorRGBA) {1, 1, 1, 1};

#if !GAME_TV
	float xs = .4f;
	float ys = xs/imageAspectRatio;

	gPauseQuad->points[0] = (TQ3Point3D) { -xs, -ys, 0 };
	gPauseQuad->points[1] = (TQ3Point3D) { +xs, -ys, 0 };
	gPauseQuad->points[2] = (TQ3Point3D) { +xs, +ys, 0 };
	gPauseQuad->points[3] = (TQ3Point3D) { -xs, +ys, 0 };
#endif

#if OSXPPC
	gPauseQuad->vertexUVs[1].u = gPauseQuad->vertexUVs[2].u = 200.0f / POTCeil32(200);
	gPauseQuad->vertexUVs[0].v = gPauseQuad->vertexUVs[1].v = 152.0f / POTCeil32(152);
#endif

			/*******************/
			/* LET USER SELECT */
			/*******************/


#if !GAME_TV
	TQ3Point2D prevMousePos = GetMousePosition();
#endif

	bool ignoreThumbstick = true;

	while (1)
	{
		QD3D_DrawScene(gGameViewInfoPtr, DrawTerrain);
		DoSDLMaintenance();
		UpdateInput();
		SDL_Delay(10);


#if GAME_TV
		const bool canResume = gSDLGamepad != NULL;
#else
		const bool canResume = true;
#endif

		if (canResume && (GetNewKeyState(kKey_Pause) || GetNewKeyState(kKey_UI_Cancel)))		// see if ESC out
		{
			curState = kPauseChoice_Resume;
			break;
		}

		if (gPauseQuad->diffuseColor.a >= 0.9f)
		{
#if GAME_TV
			const int lastChoice = kPauseChoice_Bail;
			const bool mouseMoved = false;
#else
			const int lastChoice = kPauseChoice_Quit;
			TQ3Point2D newMousePos = GetMousePosition();
			bool mouseMoved = prevMousePos.x != newMousePos.x || prevMousePos.y != newMousePos.y;
#endif

			int newState = curState;

#if !GAME_TV
			if (mouseMoved)
			{
				TQ3Point3D mouse = {newMousePos.x, newMousePos.y, 0};
				Q3Point3D_Transform(&mouse, &gWindowToFrustumCorrectAspect, &mouse);

				if      (mouse.x < -xs) newState = kPauseChoice_Null;
				else if (mouse.x > +xs) newState = kPauseChoice_Null;
				else if (mouse.y > ys*+.15f) newState = kPauseChoice_Null;
				else if (mouse.y > ys*-.17f) newState = kPauseChoice_Resume;
				else if (mouse.y > ys*-.47f) newState = kPauseChoice_Bail;
				else if (mouse.y > ys*-.81f) newState = kPauseChoice_Quit;
				else newState = kPauseChoice_Null;

				prevMousePos = newMousePos;
			}
#endif

			if (!mouseMoved || newState == kPauseChoice_Null)
			{
				int delta = 0;

				TQ3Vector2D thumb = GetThumbStickVector(false);
				if (!ignoreThumbstick)
				{
					if (fabsf(thumb.y) > 0.5f)
					{
						delta = (thumb.y < 0) ? -1 : 1;
						ignoreThumbstick = true;
					}
				}
				else
				{
					if (fabsf(thumb.y) < 0.5f)
					{
						ignoreThumbstick = false;
					}
				}

				if (GetNewKeyState(kKey_Forward))
					delta = -1;

				if (GetNewKeyState(kKey_Backward))
					delta = 1;

				if (delta != 0)
				{
					if (newState == kPauseChoice_Null)
						newState = kPauseChoice_Resume;
					else
					{
						newState += delta;
						if (newState < 0)
							newState = 0;
						else if (newState > lastChoice)
							newState = lastChoice;
					}
				}
			}

			if (curState != newState)
			{
				curState = newState;
				GAME_ASSERT(curState >= 0 && curState < NUM_PAUSE_TEXTURES);
				gPauseQuad->glTextureName = textures[newState];
				if (curState != 3)
					PlayEffect(EFFECT_SELECT);
			}

			// Confirm selection
			if (newState != kPauseChoice_Null		// ensure mouse is within frame to proceed
				&& (canResume || newState != kPauseChoice_Resume)
				&& (FlushMouseButtonPress() || GetNewKeyState(kKey_UI_Confirm) || GetNewKeyState(kKey_UI_PadConfirm)))
			{
				break;
			}
		}

		// Check </> keys to prepare good-looking screenshots
		CheckPauseCameraKeys();
	}
	while(FlushMouseButtonPress());							// wait for button up

	ResetInputState();

	gIsGamePaused = false;

			/* FREE MESH/TEXTURES */

	Render_DeleteTextures(NUM_PAUSE_TEXTURES, textures);
	Q3TriMeshData_Dispose(gPauseQuad);
	gPauseQuad = nil;

#if GAME_TV
	Q3TriMeshData_Dispose(gNoControllerMesh);
	gNoControllerMesh = nil;

	if (gSaveReminderMesh)
	{
		Q3TriMeshData_Dispose(gSaveReminderMesh);
		gSaveReminderMesh = nil;
	}
#endif

			/* HANDLE RESULT */

	switch (curState)
	{
		case	1:
				gGameOverFlag = true;
				break;
				
		case	2:
				CleanQuit();
	}


	SDL_HideCursor();


			/* CLEANUP */
			
	QD3D_CalcFramesPerSecond();
	QD3D_CalcFramesPerSecond();
	
	gPlayerObj->AccelVector.x =					// neutralize this
	gPlayerObj->AccelVector.y = 0;

	GetMouseDelta(&dummy,&dummy);				// read this once to prevent mouse boom

	PauseAllChannels(false);
}



#pragma mark -

/********************** DO PANGEA LOGO **********************************/

void DoPangeaLogo(void)
{
OSErr		err;
TQ3Point3D			cameraFrom = { 0, 0, 70.0 };
QD3DSetupInputType		viewDef;
FSSpec			spec;
TQ3ColorRGB				lightColor = { 1.0, 1.0, .9 };
TQ3Vector3D				fillDirection1 = { 1, -.4, -.8 };			// key
TQ3Vector3D				fillDirection2 = { -.7, -.2, -.9 };			// fill

float			fotime = 0;
Boolean			fo = false;

	GameScreenToBlack();

			/* MAKE VIEW */

	QD3D_NewViewDef(&viewDef);
	viewDef.camera.hither 			= 10;
	viewDef.camera.yon 				= 2000;
	viewDef.camera.fov 				= .9;
	viewDef.camera.from				= cameraFrom;
	viewDef.view.clearColor			= TQ3ColorRGBA_FromInt(0x000000FF);
	viewDef.styles.usePhong 		= false;

	viewDef.lights.numFillLights 	= 2;
	viewDef.lights.ambientBrightness = 0.3;
	viewDef.lights.fillDirection[0] = fillDirection1;
	viewDef.lights.fillDirection[1] = fillDirection2;
	viewDef.lights.fillColor[0] 	= lightColor;
	viewDef.lights.fillColor[1] 	= lightColor;
	viewDef.lights.fillBrightness[0] = 1.0;
	viewDef.lights.fillBrightness[1] = .2;

	viewDef.lights.fogStart 	= .5;
	viewDef.lights.fogEnd 		= 1.0;

	QD3D_SetupWindow(&viewDef, &gGameViewInfoPtr);


			/* LOAD ART */
			
	err = FSMakeFSSpec(gDataSpec.vRefNum, gDataSpec.parID, ":Models:Pangea.3dmf", &spec);		// load other models
	GAME_ASSERT(err == noErr);
	LoadGrouped3DMF(&spec,MODEL_GROUP_TITLE);	




			/***************/
			/* MAKE MODELS */
			/***************/
				
			/* BACKGROUND */
			
	gNewObjectDefinition.group 		= MODEL_GROUP_PANGEA;	
	gNewObjectDefinition.type 		= 1;
	gNewObjectDefinition.coord.x 	= 0;
	gNewObjectDefinition.coord.y 	= 0;
	gNewObjectDefinition.coord.z 	= -180;	
	gNewObjectDefinition.flags 		= STATUS_BIT_NULLSHADER;
	gNewObjectDefinition.slot 		= 50;
	gNewObjectDefinition.moveCall 	= MoveLogoBG;
	gNewObjectDefinition.rot 		= 0;
	gNewObjectDefinition.scale 		= 10;
	MakeNewDisplayGroupObject(&gNewObjectDefinition);


			/* LOGO */
		
	gNewObjectDefinition.group 		= MODEL_GROUP_PANGEA;	
	gNewObjectDefinition.type 		= 0;
	gNewObjectDefinition.coord.x 	= 0;
	gNewObjectDefinition.coord.y 	= 0;
	gNewObjectDefinition.coord.z 	= -100;	
	gNewObjectDefinition.flags 		= STATUS_BIT_REFLECTIONMAP;
	gNewObjectDefinition.slot 		= 50;
	gNewObjectDefinition.moveCall 	= MovePangeaLogoPart;
	gNewObjectDefinition.rot 		= PI/2;
	gNewObjectDefinition.scale 		= .18;
	MakeNewDisplayGroupObject(&gNewObjectDefinition);
	
	
	MakeFadeEvent(true);	
	
			/*************/
			/* MAIN LOOP */
			/*************/
			
	PlaySong(SONG_PANGEA,false);			
	QD3D_CalcFramesPerSecond();					

	while (gSongPlayingFlag)					// wait until song stops
	{
		QD3D_CalcFramesPerSecond();					
	
		UpdateInput();
		if (GetSkipScreenInput())
		{
			if (!fo)
				GammaFadeOut(true);
			break;
		}

		MoveObjects();

		QD3D_DrawScene(gGameViewInfoPtr,DrawObjects);	

		fotime += gFramesPerSecondFrac;
		if ((fotime > 7.0f) && (!fo))
		{
			MakeFadeEvent(false);
			fo = true;
		}		

		DoSDLMaintenance();
	}


			/***********/
			/* CLEANUP */
			/***********/
			
	DeleteAllObjects();
	Free3DMFGroup(MODEL_GROUP_TITLE);
	QD3D_DisposeWindowSetup(&gGameViewInfoPtr);		
	KillSong();
	GameScreenToBlack();
	Pomme_FlushPtrTracking(true);
}


/********************* MOVE PANGEA LOGO PART ***************************/

static void MovePangeaLogoPart(ObjNode *theNode)
{
//	theNode->Coord.z += gFramesPerSecondFrac * 45;		
	theNode->Rot.y -= gFramesPerSecondFrac * .3;		
	UpdateObjectTransforms(theNode);
}


/****************** MOVE LOGO BG ******************/

static void MoveLogoBG(ObjNode *theNode)
{
	theNode->Coord.z += 15.0f * gFramesPerSecondFrac;
	UpdateObjectTransforms(theNode);
}
