// RENDERER COMMON.C
// (C)2021 Iliyas Jorio
// This file is part of Bugdom. https://github.com/jorio/bugdom
//
// Parts of the renderer that don't depend on the graphics API:
// the mesh queue, 3DMF textures, and screen layout.


/****************************/
/*    EXTERNALS             */
/****************************/

#include "game.h"
#include "renderer_internal.h"
#include <SDL3/SDL.h>


#pragma mark -

/****************************/
/*    CONSTANTS             */
/****************************/

const TQ3Point3D kQ3Point3D_Zero = {0, 0, 0};

static const RenderModifiers kDefaultRenderMods =
{
	.statusBits = 0,
	.diffuseColor = {1,1,1,1},
	.autoFadeFactor = 1.0f,
	.drawOrder = 0,
};

const RenderModifiers kDefaultRenderMods_UI =
{
	.statusBits = STATUS_BIT_NULLSHADER | STATUS_BIT_NOFOG | STATUS_BIT_NOZWRITE,
	.diffuseColor = {1,1,1,1},
	.autoFadeFactor = 1.0f,
	.drawOrder = kDrawOrder_UI
};

static const RenderModifiers kDefaultRenderMods_FadeOverlay =
{
	.statusBits = STATUS_BIT_NULLSHADER | STATUS_BIT_NOFOG | STATUS_BIT_NOZWRITE,
	.diffuseColor = {1,1,1,1},
	.autoFadeFactor = 1.0f,
	.drawOrder = kDrawOrder_FadeOverlay
};

const RenderModifiers kDefaultRenderMods_DebugUI =
{
	.statusBits = STATUS_BIT_NULLSHADER | STATUS_BIT_NOFOG | STATUS_BIT_NOZWRITE | STATUS_BIT_KEEPBACKFACES | STATUS_BIT_DONTCULL,
	.diffuseColor = {1,1,1,1},
	.autoFadeFactor = 1.0f,
	.drawOrder = kDrawOrder_DebugUI
};

const RenderModifiers kDefaultRenderMods_Pillarbox =
{
	.statusBits = STATUS_BIT_NULLSHADER | STATUS_BIT_NOFOG | STATUS_BIT_NOZWRITE | STATUS_BIT_KEEPBACKFACES | STATUS_BIT_DONTCULL,
	.diffuseColor = {0,0,0,1},
	.autoFadeFactor = 1.0f,
	.drawOrder = kDrawOrder_DebugUI
};

#pragma mark -

/****************************/
/*    VARIABLES             */
/****************************/

static MeshQueueEntry		gMeshQueueEntryPool[MESHQUEUE_MAX_SIZE];
MeshQueueEntry*				gMeshQueuePtrs[MESHQUEUE_MAX_SIZE];
int							gMeshQueueSize = 0;
bool						gFrameStarted = false;

float gGammaFadeFactor = 1.0f;

static TQ3TriMeshData* gFullscreenQuad = nil;

#pragma mark -

/****************************/
/*    MESH QUEUE            */
/****************************/

static int DrawOrderComparator(const void* a_void, const void* b_void)
{
	static const int AFirst		= -1;
	static const int BFirst		= +1;
	static const int DontCare	= 0;

	const MeshQueueEntry* a = *(MeshQueueEntry**) a_void;
	const MeshQueueEntry* b = *(MeshQueueEntry**) b_void;

	// First check manual priority

	if (a->mods->drawOrder < b->mods->drawOrder)
		return AFirst;

	if (a->mods->drawOrder > b->mods->drawOrder)
		return BFirst;

	// A and B have the same manual priority
	// Compare their transparencies (opaque meshes go first)

	if (a->meshIsTransparent != b->meshIsTransparent)
	{
		return b->meshIsTransparent? AFirst: BFirst;
	}

	// A and B have the same manual priority AND transparency
	// Compare their depths

	if (!a->meshIsTransparent)					// both A and B are OPAQUE meshes: order them front-to-back
	{
		if (a->depth < b->depth)				// A is closer to the camera, draw it first
			return AFirst;

		if (a->depth > b->depth)				// B is closer to the camera, draw it first
			return BFirst;
	}
	else										// both A and B are TRANSPARENT meshes: order them back-to-front
	{
		if (a->depth < b->depth)				// A is closer to the camera, draw it last
			return BFirst;

		if (a->depth > b->depth)				// B is closer to the camera, draw it last
			return AFirst;
	}

	return DontCare;
}

void RenderQueue_Init(void)
{
	// Set up mesh queue
	gMeshQueueSize = 0;
	SDL_memset(gMeshQueuePtrs, 0, sizeof(gMeshQueuePtrs));

	// Set up fullscreen overlay quad
	if (!gFullscreenQuad)
	{
		gFullscreenQuad = MakeQuadMesh_UI(0, 0, GAME_VIEW_WIDTH, GAME_VIEW_HEIGHT, 0, 0, 1, 1);
	}
}

void RenderQueue_StartFrame(void)
{
	// Clear rendering statistics
	SDL_memset(&gRenderStats, 0, sizeof(gRenderStats));

	// Clear mesh queue
	gMeshQueueSize = 0;

	GAME_ASSERT(!gFrameStarted);
	gFrameStarted = true;
}

void RenderQueue_Sort(void)
{
	// Opaque meshes are sorted front-to-back,
	// followed by transparent meshes, sorted back-to-front.
	SDL_qsort(
			gMeshQueuePtrs,
			gMeshQueueSize,
			sizeof(gMeshQueuePtrs[0]),
			DrawOrderComparator
	);
}

void Render_EndScene(void)
{
	if (gFullscreenQuad)
	{
		Q3TriMeshData_Dispose(gFullscreenQuad);
		gFullscreenQuad = NULL;
	}
}

void Render_SetDefaultModifiers(RenderModifiers* dest)
{
	SDL_memcpy(dest, &kDefaultRenderMods, sizeof(RenderModifiers));
}

static inline float WorldPointToDepth(const TQ3Point3D p)
{
	// This is a simplification of:
	//
	//     Q3Point3D_Transform(&p, &gCameraWorldToFrustumMatrix, &p);
	//     return p.z;
	//
	// This is enough to give us an idea of the depth of a point relative to another.

#define M(x,y) gCameraWorldToFrustumMatrix.value[x][y]
	return p.x*M(0,2) + p.y*M(1,2) + p.z*M(2,2);
#undef M
}

static float GetDepth(
		int						numMeshes,
		TQ3TriMeshData**		meshList,
		const TQ3Point3D*		centerCoord)
{
	if (centerCoord)
	{
		return WorldPointToDepth(*centerCoord);
	}
	else
	{
		// Average centers of all bounding boxes
		float mult = (float) numMeshes / 2.0f;
		TQ3Point3D center = (TQ3Point3D) { 0, 0, 0 };
		for (int i = 0; i < numMeshes; i++)
		{
			center.x += (meshList[i]->bBox.min.x + meshList[i]->bBox.max.x) * mult;
			center.y += (meshList[i]->bBox.min.y + meshList[i]->bBox.max.y) * mult;
			center.z += (meshList[i]->bBox.min.z + meshList[i]->bBox.max.z) * mult;
		}
		return WorldPointToDepth(center);
	}
}

static bool IsMeshTransparent(const TQ3TriMeshData* mesh, const RenderModifiers* mods)
{
	return	mesh->texturingMode == kQ3TexturingModeAlphaBlend
			|| mesh->diffuseColor.a < .999f
			|| mods->diffuseColor.a < .999f
			|| mods->autoFadeFactor < .999f
			|| (mods->statusBits & STATUS_BIT_GLOW)
	;
}

static MeshQueueEntry* NewMeshQueueEntry(void)
{
	MeshQueueEntry* entry = &gMeshQueueEntryPool[gMeshQueueSize];
	gMeshQueuePtrs[gMeshQueueSize] = entry;
	gMeshQueueSize++;
	return entry;
}

void Render_SubmitMeshList(
		int						numMeshes,
		TQ3TriMeshData**		meshList,
		const TQ3Matrix4x4*		transform,
		const RenderModifiers*	mods,
		const TQ3Point3D*		centerCoord)
{
	if (numMeshes <= 0)
		SDL_Log("not drawing this!\n");

	GAME_ASSERT(gFrameStarted);
	GAME_ASSERT(gMeshQueueSize + numMeshes <= MESHQUEUE_MAX_SIZE);

	float depth = GetDepth(numMeshes, meshList, centerCoord);

	for (int i = 0; i < numMeshes; i++)
	{
		MeshQueueEntry* entry = NewMeshQueueEntry();
		entry->mesh				= meshList[i];
		entry->transform		= transform;
		entry->mods				= mods ? mods : &kDefaultRenderMods;
		entry->depth			= depth;
		entry->meshIsTransparent= IsMeshTransparent(entry->mesh, entry->mods);

		gRenderStats.meshesPass1++;
		gRenderStats.triangles += entry->mesh->numTriangles;

		GAME_ASSERT(!(entry->mods->statusBits & STATUS_BIT_HIDDEN));
	}
}

void Render_SubmitMesh(
		const TQ3TriMeshData*	mesh,
		const TQ3Matrix4x4*		transform,
		const RenderModifiers*	mods,
		const TQ3Point3D*		centerCoord)
{
	GAME_ASSERT(gFrameStarted);
	GAME_ASSERT(gMeshQueueSize < MESHQUEUE_MAX_SIZE);

	MeshQueueEntry* entry = NewMeshQueueEntry();
	entry->mesh				= mesh;
	entry->transform		= transform;
	entry->mods				= mods ? mods : &kDefaultRenderMods;
	entry->depth			= GetDepth(1, (TQ3TriMeshData **) &mesh, centerCoord);
	entry->meshIsTransparent= IsMeshTransparent(entry->mesh, entry->mods);

	gRenderStats.meshesPass1++;
	gRenderStats.triangles += entry->mesh->numTriangles;

	GAME_ASSERT(!(entry->mods->statusBits & STATUS_BIT_HIDDEN));
}

#pragma mark -

/****************************/
/*    TEXTURES              */
/****************************/

void Render_Load3DMFTextures(TQ3MetaFile* metaFile, RendererTextureName* outTextureNames, bool forceClampUVs)
{
	for (int i = 0; i < metaFile->numTextures; i++)
	{
		TQ3TextureShader* textureShader = &metaFile->textures[i];

		GAME_ASSERT(textureShader->pixmap);

		TQ3TexturingMode meshTexturingMode = kQ3TexturingModeOff;
		RendererTextureFormat textureFormat;
		RendererPixelFormat pixelFormat;
		switch (textureShader->pixmap->pixelType)
		{
			case kQ3PixelTypeRGB32:
				meshTexturingMode = kQ3TexturingModeOpaque;
				textureFormat = kRendererTextureFormat_RGB;
				pixelFormat = kRendererPixelFormat_ARGB8888;
				break;
			case kQ3PixelTypeARGB32:
				meshTexturingMode = kQ3TexturingModeAlphaBlend;
				textureFormat = kRendererTextureFormat_RGBA;
				pixelFormat = kRendererPixelFormat_ARGB8888;
				break;
			case kQ3PixelTypeRGB16:
				meshTexturingMode = kQ3TexturingModeOpaque;
				textureFormat = kRendererTextureFormat_RGB;
				pixelFormat = kRendererPixelFormat_ARGB1555;
				break;
			case kQ3PixelTypeARGB16:
				meshTexturingMode = kQ3TexturingModeAlphaTest;
				textureFormat = kRendererTextureFormat_RGBA;
				pixelFormat = kRendererPixelFormat_ARGB1555;
				break;
			case kQ3PixelTypeRGB24:
				meshTexturingMode = kQ3TexturingModeOpaque;
				textureFormat = kRendererTextureFormat_RGB;
				pixelFormat = kRendererPixelFormat_BGR8;
				break;
			default:
				DoAlert("3DMF texture: Unsupported kQ3PixelType");
				continue;
		}

		int clampFlags = forceClampUVs ? kRendererTextureFlags_ClampBoth : 0;
		if (textureShader->boundaryU == kQ3ShaderUVBoundaryClamp)
			clampFlags |= kRendererTextureFlags_ClampU;
		if (textureShader->boundaryV == kQ3ShaderUVBoundaryClamp)
			clampFlags |= kRendererTextureFlags_ClampV;

		outTextureNames[i] = Render_LoadTexture(
					 textureFormat,							// format on the GPU
					 textureShader->pixmap->width,			// width in pixels
					 textureShader->pixmap->height,			// height in pixels
					 pixelFormat,							// what my format is
					 textureShader->pixmap->image,			// pointer to the actual texture pixels
					 clampFlags);

		// Set glTextureName on meshes
		for (int j = 0; j < metaFile->numMeshes; j++)
		{
			if (metaFile->meshes[j]->internalTextureID == i)
			{
				metaFile->meshes[j]->glTextureName = outTextureNames[i];
				metaFile->meshes[j]->texturingMode = meshTexturingMode;
			}
		}
	}
}

#pragma mark -

/*******************************************/
/*    BACKDROP/OVERLAY (COVER WINDOW)      */
/*******************************************/

void Render_DrawFadeOverlay(float opacity)
{
	GAME_ASSERT(gFullscreenQuad);

	gFullscreenQuad->texturingMode = kQ3TexturingModeOff;
	gFullscreenQuad->diffuseColor = (TQ3ColorRGBA) { 0,0,0,1.0f-opacity };

	Render_SubmitMesh(gFullscreenQuad, NULL, &kDefaultRenderMods_FadeOverlay, &kQ3Point3D_Zero);
}

#pragma mark -

/****************************/
/*    SCREEN LAYOUT         */
/****************************/

TQ3Vector2D FitRectKeepAR(
	int logicalWidth,
	int logicalHeight,
	float displayWidth,
	float displayHeight)
{
	float displayAR = (float)displayWidth / (float)displayHeight;
	float logicalAR = (float)logicalWidth / (float)logicalHeight;

	if (displayAR >= logicalAR)
	{
		return (TQ3Vector2D) { displayHeight * logicalAR, displayHeight };
	}
	else
	{
		return (TQ3Vector2D) { displayWidth, displayWidth / logicalAR };
	}
}

TQ3Area Render_GetAdjustedViewportRect(Rect paneClip, int logicalWidth, int logicalHeight)
{
	float scaleX;
	float scaleY;
	float xoff = 0;
	float yoff = 0;

	if (!gGamePrefs.force4x3AspectRatio)
	{
		scaleX = gWindowWidth / (float)logicalWidth;	// scale clip pane to window size
		scaleY = gWindowHeight / (float)logicalHeight;
	}
	else
	{
		TQ3Vector2D fitted = FitRectKeepAR(logicalWidth, logicalHeight, gWindowWidth, gWindowHeight);
		xoff = (gWindowWidth - fitted.x) * 0.5f;
		yoff = (gWindowHeight - fitted.y) * 0.5f;
		scaleX = fitted.x / (float)logicalWidth;
		scaleY = fitted.y / (float)logicalHeight;
	}

	float left   = xoff + scaleX * paneClip.left;
	float right  = xoff + scaleX * (logicalWidth - paneClip.right);
	float top    = yoff + scaleY * paneClip.top;
	float bottom = yoff + scaleY * (logicalHeight - paneClip.bottom);

	// Floor min to avoid seam at edges of HUD if scale ratio is dirty
	left = floorf(left);
	top = floorf(top);
	// Ceil max to avoid seam at edges of HUD if scale ratio is dirty
	right = ceilf(right);
	bottom = ceilf(bottom);

	return (TQ3Area) {{left,top},{right,bottom}};
}
