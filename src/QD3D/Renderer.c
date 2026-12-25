// RENDERER.C
// OpenGL renderer. See RendererGPU.c for the SDL_GPU renderer.
// (C)2021 Iliyas Jorio
// This file is part of Bugdom. https://github.com/jorio/bugdom


/****************************/
/*    EXTERNALS             */
/****************************/

#include "game.h"
#include "renderer_internal.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>
#include <QD3D.h>

#if _DEBUG
#define CHECK_GL_ERROR()												\
	do {					 											\
		GLenum err = glGetError();										\
		if (err != GL_NO_ERROR)											\
			DoFatalGLError(err, __func__, __LINE__);					\
	} while(0)
#else
#define CHECK_GL_ERROR() do {} while(0)
#endif


#pragma mark -

/****************************/
/*    PROTOTYPES            */
/****************************/

typedef struct RendererState
{
	GLuint		boundTexture;
	bool		hasClientState_GL_TEXTURE_COORD_ARRAY;
	bool		hasClientState_GL_VERTEX_ARRAY;
	bool		hasClientState_GL_COLOR_ARRAY;
	bool		hasClientState_GL_NORMAL_ARRAY;
	bool		hasState_GL_NORMALIZE;
	bool		hasState_GL_CULL_FACE;
	bool		hasState_GL_ALPHA_TEST;
	bool		hasState_GL_DEPTH_TEST;
	bool		hasState_GL_COLOR_MATERIAL;
	bool		hasState_GL_TEXTURE_2D;
	bool		hasState_GL_BLEND;
	bool		hasState_GL_LIGHTING;
	bool		hasState_GL_FOG;
	bool		hasFlag_glDepthMask;
	bool		blendFuncIsAdditive;
	bool		sceneHasFog;
	GLboolean	wantColorMask;
	const TQ3Matrix4x4*	currentTransform;
} RendererState;

static float				gBackupVertexColors[4*65536];

#if _DEBUG
static void DoFatalGLError(GLenum error, const char* function, int line);
#endif

static void Render_BindTexture(GLuint textureName);
static void BeginDepthPass(const MeshQueueEntry* entry);
static void BeginShadingPass(const MeshQueueEntry* entry);
static void PrepareOpaqueShading(const MeshQueueEntry* entry);
static void PrepareAlphaShading(const MeshQueueEntry* entry);
static void SendGeometry(const MeshQueueEntry* entry);


#pragma mark -

/****************************/
/*    VARIABLES             */
/****************************/

static SDL_GLContext gGLContext = NULL;

static RendererState gState;

static int gNumFillLights = 0;
static TQ3Vector3D gFillLightDirections[MAX_FILL_LIGHTS];

#pragma mark -

/****************************/
/*    MACROS/HELPERS        */
/****************************/

static void __SetInitialState(GLenum stateEnum, bool* stateFlagPtr, bool initialValue)
{
	*stateFlagPtr = initialValue;
	if (initialValue)
		glEnable(stateEnum);
	else
		glDisable(stateEnum);
	CHECK_GL_ERROR();
}

static void __SetInitialClientState(GLenum stateEnum, bool* stateFlagPtr, bool initialValue)
{
	*stateFlagPtr = initialValue;
	if (initialValue)
		glEnableClientState(stateEnum);
	else
		glDisableClientState(stateEnum);
	CHECK_GL_ERROR();
}

static inline void __SetState(GLenum stateEnum, bool* stateFlagPtr, bool enable)
{
	if (enable != *stateFlagPtr)
	{
		if (enable)
			glEnable(stateEnum);
		else
			glDisable(stateEnum);
		*stateFlagPtr = enable;
	}
}

static inline void __SetClientState(GLenum stateEnum, bool* stateFlagPtr, bool enable)
{
	if (enable != *stateFlagPtr)
	{
		if (enable)
			glEnableClientState(stateEnum);
		else
			glDisableClientState(stateEnum);
		*stateFlagPtr = enable;
	}
}

#define SetInitialState(stateEnum, initialValue) __SetInitialState(stateEnum, &gState.hasState_##stateEnum, initialValue)
#define SetInitialClientState(stateEnum, initialValue) __SetInitialClientState(stateEnum, &gState.hasClientState_##stateEnum, initialValue)

#define SetState(stateEnum, value) __SetState(stateEnum, &gState.hasState_##stateEnum, (value))

#define EnableState(stateEnum) __SetState(stateEnum, &gState.hasState_##stateEnum, true)
#define EnableClientState(stateEnum) __SetClientState(stateEnum, &gState.hasClientState_##stateEnum, true)

#define DisableState(stateEnum) __SetState(stateEnum, &gState.hasState_##stateEnum, false)
#define DisableClientState(stateEnum) __SetClientState(stateEnum, &gState.hasClientState_##stateEnum, false)

#define RestoreStateFromBackup(stateEnum, backup) __SetState(stateEnum, &gState.hasState_##stateEnum, (backup)->hasState_##stateEnum)
#define RestoreClientStateFromBackup(stateEnum, backup) __SetClientState(stateEnum, &gState.hasClientState_##stateEnum, (backup)->hasClientState_##stateEnum)

#define SetFlag(glFunction, value) do {				\
	if ((value) != gState.hasFlag_##glFunction) {	\
		glFunction((value)? GL_TRUE: GL_FALSE);		\
		gState.hasFlag_##glFunction = (value);		\
	} } while(0)

static inline void SetColorMask(GLboolean enable)
{
	if (enable != gState.wantColorMask)
	{
		glColorMask(enable, enable, enable, enable);
		gState.wantColorMask = enable;
	}
}

#pragma mark -

//=======================================================================================================

/****************************/
/*    API IMPLEMENTATION    */
/****************************/

#if _DEBUG
static void DoFatalGLError(GLenum error, const char* file, int line)
{
	static char alertbuf[1024];
	SDL_snprintf(alertbuf, sizeof(alertbuf), "OpenGL error 0x%x\nin %s:%d", error, file, line);
	DoFatalAlert(alertbuf);
}
#endif

void Render_CreateContext(void)
{
	gGLContext = SDL_GL_CreateContext(gSDLWindow);

	GAME_ASSERT(gGLContext);

	// On Windows, proc addresses are only valid for the current context,
	// so we must get proc addresses everytime we recreate the context.
	//Render_GetGLProcAddresses();
}

void Render_DeleteContext(void)
{
	if (gGLContext)
	{
		SDL_GL_DestroyContext(gGLContext);
		gGLContext = NULL;
	}
}

const char* Render_GetInfoString(void)
{
	static char infoString[256];
	SDL_snprintf(infoString, sizeof(infoString), "OpenGL %s, %s",
			(const char*) glGetString(GL_VERSION), (const char*) glGetString(GL_RENDERER));
	return infoString;
}

void Render_SetVSync(bool enable)
{
	SDL_GL_SetSwapInterval(enable ? 1 : 0);
}

void Render_InitState(const TQ3ColorRGBA* clearColor)
{
	SetInitialClientState(GL_VERTEX_ARRAY,				true);
	SetInitialClientState(GL_NORMAL_ARRAY,				false);
	SetInitialClientState(GL_COLOR_ARRAY,				false);
	SetInitialClientState(GL_TEXTURE_COORD_ARRAY,		false);
	SetInitialState(GL_NORMALIZE,		true);		// Normalize normal vectors. Required so lighting looks correct on scaled meshes.
	SetInitialState(GL_CULL_FACE,		true);
	SetInitialState(GL_ALPHA_TEST,		true);
	SetInitialState(GL_DEPTH_TEST,		true);
	SetInitialState(GL_COLOR_MATERIAL,	true);
	SetInitialState(GL_TEXTURE_2D,		false);
	SetInitialState(GL_BLEND,			false);
	SetInitialState(GL_LIGHTING,		true);
	SetInitialState(GL_FOG,				false);

	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	gState.blendFuncIsAdditive = false;		// must match glBlendFunc call above!
	
	glDepthMask(true);
	gState.hasFlag_glDepthMask = true;		// must match glDepthMask call above!

	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	gState.wantColorMask = true;			// must match glColorMask call above!

	glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
	
	gState.boundTexture = 0;
	gState.sceneHasFog = false;
	gState.currentTransform = NULL;

	glClearColor(clearColor->r, clearColor->g, clearColor->b, 1.0f);
	
	// Set misc GL defaults that apply throughout the entire game
	glAlphaFunc(GL_GREATER, 0.4999f);
	glFrontFace(GL_CCW);
	glColorMaterial(GL_FRONT_AND_BACK, GL_AMBIENT_AND_DIFFUSE);

	RenderQueue_Init();

	// Clear the buffers
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

	CHECK_GL_ERROR();
}

void Render_EnableFog(
		float camHither,
		float camYon,
		float fogHither,
		float fogYon,
		TQ3ColorRGBA fogColor)
{
	(void) camHither;

	glHint(GL_FOG_HINT,		GL_NICEST);
	glFogi(GL_FOG_MODE,		GL_LINEAR);
	glFogf(GL_FOG_START,	fogHither * camYon);
	glFogf(GL_FOG_END,		fogYon * camYon);
	glFogfv(GL_FOG_COLOR,	&fogColor.r);
	gState.sceneHasFog = true;
}

void Render_DisableFog(void)
{
	gState.sceneHasFog = false;
}

#pragma mark -

void Render_SetAmbientLight(const TQ3ColorRGB* color)
{
	GLfloat ambient[4] = { color->r, color->g, color->b, 1 };
	glLightModelfv(GL_LIGHT_MODEL_AMBIENT, ambient);
	CHECK_GL_ERROR();
}

void Render_SetFillLights(int numLights, const TQ3Vector3D* directions, const TQ3ColorRGB* colors)
{
	GAME_ASSERT(numLights >= 0 && numLights <= MAX_FILL_LIGHTS);

	gNumFillLights = numLights;

	for (int i = 0; i < numLights; i++)
	{
		static const GLfloat lightAmbient[4] = { 0, 0, 0, 1 };
		GLfloat diffuse[4] = { colors[i].r, colors[i].g, colors[i].b, 1 };

		// OpenGL transforms light directions by the modelview matrix that is current when they are set.
		// So, hold on to them until Render_SetCameraMatrices.
		gFillLightDirections[i] = directions[i];

		glLightfv(GL_LIGHT0+i, GL_AMBIENT, lightAmbient);
		glLightfv(GL_LIGHT0+i, GL_DIFFUSE, diffuse);
		glEnable(GL_LIGHT0+i);
	}

	for (int i = numLights; i < MAX_FILL_LIGHTS; i++)
	{
		glDisable(GL_LIGHT0+i);
	}

	CHECK_GL_ERROR();
}

void Render_SetCameraMatrices(const TQ3Matrix4x4* viewToFrustum, const TQ3Matrix4x4* worldToView)
{
	glMatrixMode(GL_PROJECTION);
	glLoadMatrixf(&viewToFrustum->value[0][0]);

	glMatrixMode(GL_MODELVIEW);
	glLoadMatrixf(&worldToView->value[0][0]);

	// Update light directions now that the modelview matrix is up to date
	for (int i = 0; i < gNumFillLights; i++)
	{
		GLfloat lightVec[4] =
		{
			-gFillLightDirections[i].x,			// negate vector because OpenGL wants the direction towards the light
			-gFillLightDirections[i].y,
			-gFillLightDirections[i].z,
			0,									// when w==0, this is a directional light, if 1 then point light
		};
		glLightfv(GL_LIGHT0+i, GL_POSITION, lightVec);
	}

	CHECK_GL_ERROR();
}

#pragma mark -

static void GetGLPixelFormat(RendererPixelFormat pixelFormat, GLenum* outFormat, GLenum* outType)
{
	switch (pixelFormat)
	{
		case kRendererPixelFormat_RGBA8:
			*outFormat = GL_RGBA;
			*outType = GL_UNSIGNED_BYTE;
			break;

		case kRendererPixelFormat_BGR8:
			*outFormat = GL_BGR;
			*outType = GL_UNSIGNED_BYTE;
			break;

		case kRendererPixelFormat_ARGB8888:
			*outFormat = GL_BGRA;
			*outType = GL_UNSIGNED_INT_8_8_8_8_REV;
			break;

		case kRendererPixelFormat_ARGB1555:
			*outFormat = GL_BGRA;
			*outType = GL_UNSIGNED_SHORT_1_5_5_5_REV;
			break;

		default:
			DoFatalAlert("Unsupported renderer pixel format");
			break;
	}
}

static void Render_BindTexture(GLuint textureName)
{
	if (gState.boundTexture != textureName)
	{
		glBindTexture(GL_TEXTURE_2D, textureName);
		gState.boundTexture = textureName;
	}
}

RendererTextureName Render_LoadTexture(
		RendererTextureFormat textureFormat,
		int width,
		int height,
		RendererPixelFormat pixelFormat,
		const void* pixels,
		RendererTextureFlags flags)
{
	GAME_ASSERT(gGLContext);

	GLuint textureName;
	GLenum bufferFormat = 0;
	GLenum bufferType = 0;
	GetGLPixelFormat(pixelFormat, &bufferFormat, &bufferType);

	glGenTextures(1, &textureName);
	CHECK_GL_ERROR();

	Render_BindTexture(textureName);				// this is now the currently active texture
	CHECK_GL_ERROR();

	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, !gGamePrefs.lowDetail? GL_LINEAR: GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, !gGamePrefs.lowDetail? GL_LINEAR: GL_NEAREST);

	if (flags & kRendererTextureFlags_ClampU)
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);

	if (flags & kRendererTextureFlags_ClampV)
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

	glTexImage2D(
			GL_TEXTURE_2D,
			0,						// mipmap level
			textureFormat == kRendererTextureFormat_RGBA ? GL_RGBA : GL_RGB,	// format in OpenGL
			width,					// width in pixels
			height,					// height in pixels
			0,						// border
			bufferFormat,			// what my format is
			bufferType,				// size of each r,g,b
			pixels);				// pointer to the actual texture pixels
	CHECK_GL_ERROR();

	return textureName;
}

void Render_UpdateTexture(
		RendererTextureName textureName,
		int x,
		int y,
		int width,
		int height,
		RendererPixelFormat pixelFormat,
		const void* pixels,
		int rowLengthInPixels)
{
	GLint pUnpackRowLength = 0;
	GLenum bufferFormat = 0;
	GLenum bufferType = 0;
	GetGLPixelFormat(pixelFormat, &bufferFormat, &bufferType);

	Render_BindTexture(textureName);

	// Set unpack row length (if valid row length given)
	if (rowLengthInPixels > 0)
	{
		glGetIntegerv(GL_UNPACK_ROW_LENGTH, &pUnpackRowLength);
		glPixelStorei(GL_UNPACK_ROW_LENGTH, rowLengthInPixels);
	}

	glTexSubImage2D(
			GL_TEXTURE_2D,
			0,
			x,
			y,
			width,
			height,
			bufferFormat,
			bufferType,
			pixels);
	CHECK_GL_ERROR();

	// Restore unpack row length
	if (rowLengthInPixels > 0)
	{
		glPixelStorei(GL_UNPACK_ROW_LENGTH, pUnpackRowLength);
	}
}

void Render_DeleteTextures(int numTextures, const RendererTextureName* textureNames)
{
	glDeleteTextures(numTextures, textureNames);

	// OpenGL unbinds a texture when it is deleted, and may reuse its name later
	for (int i = 0; i < numTextures; i++)
	{
		if (textureNames[i] == gState.boundTexture)
			gState.boundTexture = 0;
	}
}

#pragma mark -

void Render_StartFrame(void)
{
	bool didMakeCurrent = SDL_GL_MakeCurrent(gSDLWindow, gGLContext);
	GAME_ASSERT_MESSAGE(didMakeCurrent, SDL_GetError());

	RenderQueue_StartFrame();

	// Clear color & depth buffers.
	SetFlag(glDepthMask, true);	// The depth mask must be re-enabled so we can clear the depth buffer.

	GLbitfield clearWhat = GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT;
#if OSXPPC
	// On PPC, bypass clear color in lawn levels (the cyc covers enough of the view)
	if (gIsInGame && gLevelType == LEVEL_TYPE_LAWN && gCyclorama && gDebugMode != DEBUG_MODE_WIREFRAME)
		clearWhat &= ~GL_COLOR_BUFFER_BIT;
#endif
	glClear(clearWhat);

	GAME_ASSERT(gState.currentTransform == NULL);
}

void Render_SetViewport(int x, int y, int w, int h)
{
	glViewport(x, y, w, h);
}

void Render_FlushQueue(void)
{
	GAME_ASSERT(gFrameStarted);

	// Nothing to draw?
	if (gMeshQueueSize == 0)
		return;

	RenderQueue_Sort();

	//--------------------------------------------------------------
	// PASS 1: OPAQUE COLOR + DEPTH
	// - Draw opaque meshes (pre-sorted front-to-back) to color AND depth buffers.
	// - Draw transparent meshes (pre-sorted back-to-front after opaque meshes) to depth buffer only.

	int numDeferredColorMeshes = 0;

	glDepthFunc(GL_LESS);
	DisableState(GL_BLEND);

	for (int i = 0; i < gMeshQueueSize; i++)
	{
		MeshQueueEntry* entry = gMeshQueuePtrs[i];

		if (!entry->meshIsTransparent)
		{
			// If the mesh is opaque, draw it now
			BeginShadingPass(entry);
			PrepareOpaqueShading(entry);
			SendGeometry(entry);
		}
		else
		{
			// The mesh is transparent -- defer its color pass
			GAME_ASSERT(numDeferredColorMeshes <= i);
			gMeshQueuePtrs[numDeferredColorMeshes++] = entry;		// shoot back to start of queue for next pass

			// If a transparent mesh wants to write to the Z-buffer, do it now
			if (!(entry->mods->statusBits & STATUS_BIT_NOZWRITE))
			{
				BeginDepthPass(entry);
				SendGeometry(entry);
			}
		}
	}

	//--------------------------------------------------------------
	// PASS 2: ALPHA-BLENDED COLOR
	// - Draw transparent meshes to color buffer only

	gRenderStats.meshesPass2 += numDeferredColorMeshes;

	if (numDeferredColorMeshes > 0)
	{
		EnableState(GL_BLEND);
		DisableState(GL_ALPHA_TEST);
		SetFlag(glDepthMask, false);	// don't write to z buffer
		glDepthFunc(GL_LEQUAL);			// LEQUAL: our meshes' depth info is already in the z buffer (written in pass 1)

		for (int i = 0; i < numDeferredColorMeshes; i++)
		{
			const MeshQueueEntry* entry = gMeshQueuePtrs[i];
			BeginShadingPass(entry);
			PrepareAlphaShading(entry);
			SendGeometry(entry);
		}
	}

	//--------------------------------------------------------------
	// CLEAN UP

	// Clear mesh draw queue
	gMeshQueueSize = 0;

	// Clear transform
	if (NULL != gState.currentTransform)
	{
		glPopMatrix();
		gState.currentTransform = NULL;
	}
}

void Render_EndFrame(void)
{
	GAME_ASSERT(gFrameStarted);

	Render_FlushQueue();

	gFrameStarted = false;

	SDL_GL_SwapWindow(gSDLWindow);
}

#pragma mark -

static void SendGeometry(const MeshQueueEntry* entry)
{
	uint32_t statusBits = entry->mods->statusBits;

	const TQ3TriMeshData* mesh = entry->mesh;

	// Cull backfaces or not
	SetState(GL_CULL_FACE, !(statusBits & STATUS_BIT_KEEPBACKFACES));

	// To keep backfaces on a transparent mesh, draw backfaces first, then frontfaces.
	// This enhances the appearance of e.g. translucent spheres,
	// without the need to depth-sort individual faces.
	if (statusBits & STATUS_BIT_KEEPBACKFACES_2PASS)
		glCullFace(GL_FRONT);		// Pass 1: draw backfaces (cull frontfaces)

	// Submit vertex data
	glVertexPointer(3, GL_FLOAT, 0, mesh->points);

	// Submit transformation matrix if any
	if (gState.currentTransform != entry->transform)
	{
		if (gState.currentTransform)	// nuke old transform
			glPopMatrix();

		if (entry->transform)			// apply new transform
		{
			glPushMatrix();
			glMultMatrixf((float*)entry->transform->value);
		}

		gState.currentTransform = entry->transform;
	}

	// Draw the mesh
	glDrawElements(GL_TRIANGLES, mesh->numTriangles*3, GL_UNSIGNED_INT, mesh->triangles);
	CHECK_GL_ERROR();

	// Pass 2 to draw transparent meshes without face culling (see above for an explanation)
	if (statusBits & STATUS_BIT_KEEPBACKFACES_2PASS)
	{
		// Restored glCullFace to GL_BACK, which is the default for all other meshes.
		glCullFace(GL_BACK);	// pass 2: draw frontfaces (cull backfaces)

		// Draw the mesh again
		glDrawElements(GL_TRIANGLES, mesh->numTriangles * 3, GL_UNSIGNED_INT, mesh->triangles);
		CHECK_GL_ERROR();
	}
}

static void BeginDepthPass(const MeshQueueEntry* entry)
{
	const TQ3TriMeshData* mesh = entry->mesh;
	uint32_t statusBits = entry->mods->statusBits;

	GAME_ASSERT(!(statusBits & STATUS_BIT_NOZWRITE));		// assume nozwrite objects were filtered out

	// Never write to color buffer in this pass
	SetColorMask(GL_FALSE);

	// Always write to depth buffer in this pass
	SetFlag(glDepthMask, true);

	glColor4f(1,1,1,1);
	DisableClientState(GL_COLOR_ARRAY);
	DisableClientState(GL_NORMAL_ARRAY);
	EnableState(GL_DEPTH_TEST);

	DisableState(GL_LIGHTING);
	DisableState(GL_FOG);

	// Texture mapping
	if (gDebugMode != DEBUG_MODE_NOTEXTURES &&
			(mesh->texturingMode & kQ3TexturingModeExt_OpacityModeMask) != kQ3TexturingModeOff)
	{
		GAME_ASSERT(mesh->vertexUVs);

		EnableState(GL_ALPHA_TEST);
		EnableState(GL_TEXTURE_2D);
		EnableClientState(GL_TEXTURE_COORD_ARRAY);
		Render_BindTexture(mesh->glTextureName);
		glTexCoordPointer(2, GL_FLOAT, 0, mesh->vertexUVs);
		CHECK_GL_ERROR();
	}
	else
	{
		DisableState(GL_ALPHA_TEST);
		DisableState(GL_TEXTURE_2D);
		DisableClientState(GL_TEXTURE_COORD_ARRAY);
		CHECK_GL_ERROR();
	}
}

static void BeginShadingPass(const MeshQueueEntry* entry)
{
	const TQ3TriMeshData* mesh = entry->mesh;
	uint32_t statusBits = entry->mods->statusBits;

	// Always write to color mask in this pass
	SetColorMask(GL_TRUE);

	// Environment map effect
	if (statusBits & STATUS_BIT_REFLECTIONMAP)
		EnvironmentMapTriMesh(mesh, entry->transform);

	// Apply gouraud or null illumination
	SetState(GL_LIGHTING,
			!( (statusBits & STATUS_BIT_NULLSHADER) || (mesh->texturingMode & kQ3TexturingModeExt_NullShaderFlag) ));

	// Apply fog or not
	SetState(GL_FOG, gState.sceneHasFog && !(statusBits & STATUS_BIT_NOFOG));

	// Texture mapping
	if (gDebugMode != DEBUG_MODE_NOTEXTURES &&
			(mesh->texturingMode & kQ3TexturingModeExt_OpacityModeMask) != kQ3TexturingModeOff)
	{
		EnableState(GL_TEXTURE_2D);
		EnableClientState(GL_TEXTURE_COORD_ARRAY);
		Render_BindTexture(mesh->glTextureName);
		glTexCoordPointer(2, GL_FLOAT, 0, (statusBits & STATUS_BIT_REFLECTIONMAP) ? gEnvMapUVs: mesh->vertexUVs);
		CHECK_GL_ERROR();
	}
	else
	{
		DisableState(GL_TEXTURE_2D);
		DisableClientState(GL_TEXTURE_COORD_ARRAY);
		CHECK_GL_ERROR();
	}

	// Submit normal data if any
	if (mesh->hasVertexNormals && !(statusBits & STATUS_BIT_NULLSHADER))
	{
		EnableClientState(GL_NORMAL_ARRAY);
		glNormalPointer(GL_FLOAT, 0, mesh->vertexNormals);
	}
	else
	{
		DisableClientState(GL_NORMAL_ARRAY);
	}
}

static void PrepareOpaqueShading(const MeshQueueEntry* entry)
{
	const TQ3TriMeshData* mesh = entry->mesh;
	const uint32_t statusBits = entry->mods->statusBits;

	TQ3TexturingMode texturingMode = (mesh->texturingMode & kQ3TexturingModeExt_OpacityModeMask);

	// Write to z-buffer
	SetFlag(glDepthMask, !(statusBits & STATUS_BIT_NOZWRITE));

	// Enable alpha testing if the mesh's texture calls for it
	SetState(GL_ALPHA_TEST, texturingMode == kQ3TexturingModeAlphaTest);

	// Per-vertex colors
	if (mesh->hasVertexColors)
	{
		EnableClientState(GL_COLOR_ARRAY);

		glColorPointer(4, GL_FLOAT, 0, mesh->vertexColors);
	}
	else
	{
		DisableClientState(GL_COLOR_ARRAY);

		// Apply diffuse color for the entire mesh
		glColor4f(
				mesh->diffuseColor.r * entry->mods->diffuseColor.r,
				mesh->diffuseColor.g * entry->mods->diffuseColor.g,
				mesh->diffuseColor.b * entry->mods->diffuseColor.b,
				1.0f);
	}
}

static void PrepareAlphaShading(const MeshQueueEntry* entry)
{
	const TQ3TriMeshData* mesh = entry->mesh;
	const uint32_t statusBits = entry->mods->statusBits;

	// Set additive alpha blending or not
	bool wantAdditive = !!(statusBits & STATUS_BIT_GLOW);
	if (gState.blendFuncIsAdditive != wantAdditive)
	{
		if (wantAdditive)
			glBlendFunc(GL_SRC_ALPHA, GL_ONE);
		else
			glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		gState.blendFuncIsAdditive = wantAdditive;
	}

	// Per-vertex colors
	if (mesh->hasVertexColors)
	{
		EnableClientState(GL_COLOR_ARRAY);

		// OpenGL ignores diffuse color (used for transparency) if we also send
		// per-vertex colors. So, apply transparency to the per-vertex color array.
		GAME_ASSERT(4 * mesh->numPoints <= (int)(sizeof(gBackupVertexColors) / sizeof(gBackupVertexColors[0])));
		int j = 0;
		for (int v = 0; v < mesh->numPoints; v++)
		{
			gBackupVertexColors[j++] = mesh->vertexColors[v].r;
			gBackupVertexColors[j++] = mesh->vertexColors[v].g;
			gBackupVertexColors[j++] = mesh->vertexColors[v].b;
			gBackupVertexColors[j++] = mesh->vertexColors[v].a * entry->mods->autoFadeFactor;
		}

		glColorPointer(4, GL_FLOAT, 0, gBackupVertexColors);
	}
	else
	{
		DisableClientState(GL_COLOR_ARRAY);

		// Apply diffuse color for the entire mesh
		glColor4f(
				mesh->diffuseColor.r * entry->mods->diffuseColor.r,
				mesh->diffuseColor.g * entry->mods->diffuseColor.g,
				mesh->diffuseColor.b * entry->mods->diffuseColor.b,
				mesh->diffuseColor.a * entry->mods->diffuseColor.a * entry->mods->autoFadeFactor);
	}
}

void Render_ResetColor(void)
{
	DisableState(GL_BLEND);
	DisableState(GL_ALPHA_TEST);
	DisableState(GL_LIGHTING);
	DisableState(GL_TEXTURE_2D);
	DisableClientState(GL_NORMAL_ARRAY);
	DisableClientState(GL_COLOR_ARRAY);
	glColor4f(1, 1, 1, 1);
}

#pragma mark -

//=======================================================================================================

/****************************/
/*    2D    */
/****************************/

void Render_Enter2D_Full640x480(void)
{
	if (gGamePrefs.force4x3AspectRatio)
	{
		TQ3Vector2D fitted = FitRectKeepAR(GAME_VIEW_WIDTH, GAME_VIEW_HEIGHT, gWindowWidth, gWindowHeight);
		glViewport(
			(GLint) (0.5f * (gWindowWidth - fitted.x)),
			(GLint) (0.5f * (gWindowHeight - fitted.y)),
			(GLint) ceilf(fitted.x),
			(GLint) ceilf(fitted.y));
	}
	else
	{
		glViewport(0, 0, gWindowWidth, gWindowHeight);
	}

	glMatrixMode(GL_PROJECTION);
	glPushMatrix();
	glLoadIdentity();
	glOrtho(0,640,480,0,0,1000);
	glMatrixMode(GL_MODELVIEW);
	glPushMatrix();
	glLoadIdentity();
}

void Render_Enter2D_NormalizedCoordinates(float aspect)
{
	glMatrixMode(GL_PROJECTION);
	glPushMatrix();
	glLoadIdentity();
	glOrtho(-aspect, aspect, -1, 1, 0, 1000);
	glMatrixMode(GL_MODELVIEW);
	glPushMatrix();
	glLoadIdentity();
}

void Render_Enter2D_NativeResolution(void)
{
	glMatrixMode(GL_PROJECTION);
	glPushMatrix();
	glLoadIdentity();
	glOrtho(0, gWindowWidth, gWindowHeight, 0, 0, 1000);
	glMatrixMode(GL_MODELVIEW);
	glPushMatrix();
	glLoadIdentity();
}

void Render_Exit2D(void)
{
	glMatrixMode(GL_PROJECTION);
	glPopMatrix();
	glMatrixMode(GL_MODELVIEW);
	glPopMatrix();
}

#if RENDERER_DEBUG_DRAW

#pragma mark -

/*******************************************/
/*    DEBUG LINES                          */
/*******************************************/

void Render_DrawDebugLine(TQ3Point3D from, TQ3Point3D to)
{
	glBegin(GL_LINES);
	glVertex3f(from.x, from.y, from.z);
	glVertex3f(to.x, to.y, to.z);
	glEnd();
}

void Render_SetWireframe(bool enable)
{
	glPolygonMode(GL_FRONT_AND_BACK, enable ? GL_LINE : GL_FILL);
}

#endif
