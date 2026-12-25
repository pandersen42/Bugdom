#pragma once

#include <QD3D.h>

// Set to 1 to compile the debug line and wireframe modes (cycle through them with F8).
#ifndef RENDERER_DEBUG_DRAW
#define RENDERER_DEBUG_DRAW 0
#endif

#pragma mark -

// Opaque handle to a texture that lives on the GPU. 0 means "no texture".
typedef uint32_t RendererTextureName;

// What the GPU should keep from the source pixels.
typedef enum
{
	kRendererTextureFormat_RGB,			// discard alpha; texture is fully opaque
	kRendererTextureFormat_RGBA,
} RendererTextureFormat;

// Layout of the source pixels in main memory.
typedef enum
{
	kRendererPixelFormat_RGBA8,			// 4 bytes per pixel, in this order: R, G, B, A
	kRendererPixelFormat_BGR8,			// 3 bytes per pixel, in this order: B, G, R
	kRendererPixelFormat_ARGB8888,		// native-endian uint32_t, alpha in most significant byte
	kRendererPixelFormat_ARGB1555,		// native-endian uint16_t, alpha in most significant bit
} RendererPixelFormat;

typedef struct RenderStats
{
	int			triangles;
	int			meshesPass1;
	int			meshesPass2;
} RenderStats;

typedef struct RenderModifiers
{
	// Copy of the status bits from ObjNode.
	uint32_t 				statusBits;

	// Diffuse color applied to the entire mesh.
	TQ3ColorRGBA			diffuseColor;

	// Auto-fade alpha factor (applied on top of the alpha in diffuseColor).
	float					autoFadeFactor;

	// Set this to override the order in which meshes are drawn.
	// The default value for most objects is 0.
	// Meshes are sorted by ascending draw order.
	// Meshes with the same draw order are sorted according to their depth relative to the camera.
	// Note that opaque meshes within the same draw order group are drawn front-to-back,
	// and transparent meshes are drawn back-to-front.
	int						drawOrder;
} RenderModifiers;

enum
{
	kDrawOrder_Terrain = -128,
	kDrawOrder_Cyclorama,
	kDrawOrder_Fences,
	kDrawOrder_Shadows,
	kDrawOrder_Default = 0,
	kDrawOrder_Ripples,
	kDrawOrder_GlowyParticles,
	kDrawOrder_UI,
	kDrawOrder_FadeOverlay,
	kDrawOrder_DebugUI,
};

typedef enum
{
	kRendererTextureFlags_None			= 0,
	kRendererTextureFlags_ClampU		= (1 << 0),
	kRendererTextureFlags_ClampV		= (1 << 1),
	kRendererTextureFlags_ClampBoth		= kRendererTextureFlags_ClampU | kRendererTextureFlags_ClampV,
	kRendererTextureFlags_SolidBlackIsAlpha	= 1 << 4,
	kRendererTextureFlags_GrayscaleIsAlpha	= 1 << 5,
	kRendererTextureFlags_KeepOriginalAlpha	= 1 << 6,
	kRendererTextureFlags_ForcePOT			= 1 << 7,
} RendererTextureFlags;

#define kQ3TexturingModeExt_OpacityModeMask		0x0000FFFF

// OR this flag to a mesh's texturingMode to force the mesh to be NULL-shaded.
#define kQ3TexturingModeExt_NullShaderFlag		0x00010000

#pragma mark -

void Render_CreateContext(void);

void Render_DeleteContext(void);

// Returns a description of the graphics API and GPU for the debug overlay.
const char* Render_GetInfoString(void);

void Render_SetVSync(bool enable);

// Fills the argument with the default mesh rendering modifiers.
void Render_SetDefaultModifiers(RenderModifiers* dest);

// Sets up the initial renderer state.
// Call this function after creating the rendering context.
void Render_InitState(const TQ3ColorRGBA* clearColor);

void Render_EndScene(void);

void Render_EnableFog(
		float camHither,
		float camYon,
		float fogHither,
		float fogYon,
		TQ3ColorRGBA fogColor
);

void Render_DisableFog(void);

#pragma mark -

// Sets the ambient light. The brightness must be premultiplied into the color.
void Render_SetAmbientLight(const TQ3ColorRGB* color);

// Sets all directional lights. Any lights from a previous call are replaced.
// Directions are in world space and point away from the light source.
// The brightness must be premultiplied into the colors.
// New directions take effect at the next call to Render_SetCameraMatrices.
void Render_SetFillLights(int numLights, const TQ3Vector3D* directions, const TQ3ColorRGB* colors);

// Sets the 3D camera. Call this once per frame, after Render_StartFrame.
void Render_SetCameraMatrices(const TQ3Matrix4x4* viewToFrustum, const TQ3Matrix4x4* worldToView);

#pragma mark -

// Creates a texture and uploads pixels to it.
// Aborts the game on failure.
RendererTextureName Render_LoadTexture(
		RendererTextureFormat textureFormat,
		int width,
		int height,
		RendererPixelFormat pixelFormat,
		const void* pixels,
		RendererTextureFlags flags
);

void Render_UpdateTexture(
		RendererTextureName textureName,
		int x,
		int y,
		int width,
		int height,
		RendererPixelFormat pixelFormat,
		const void* pixels,
		int rowLengthInPixels		// 0 if rows are tightly packed
);

// Deletes textures. Names set to 0 are ignored.
void Render_DeleteTextures(int numTextures, const RendererTextureName* textureNames);

// Uploads all textures from a 3DMF file to the GPU.
// Requires a rendering context to be active.
// outTextureNames is an array with enough capacity to hold `metaFile->numTextures` texture names.
void Render_Load3DMFTextures(TQ3MetaFile* metaFile, RendererTextureName* outTextureNames, bool forceClampUVs);

#pragma mark -

// Instructs the renderer to get ready to draw a new frame.
// Call this function before any draw/submit calls.
void Render_StartFrame(void);

// Flushes the rendering queue.
// May be called multiple times between Render_StartFrame and Render_EndFrame.
void Render_FlushQueue(void);

// Flushes the rendering queue, finishes the frame, and shows it on screen.
void Render_EndFrame(void);

void Render_SetViewport(int x, int y, int w, int h);

void Render_ResetColor(void);

#pragma mark -

// Submits a list of trimeshes for drawing.
// Arguments transform and mods may be nil.
// Rendering will actually occur in Render_FlushQueue(), after all meshes have been submitted.
// IMPORTANT: the pointers must remain valid until Render_FlushQueue().
void Render_SubmitMeshList(
		int numMeshes,
		TQ3TriMeshData** meshList,
		const TQ3Matrix4x4* transform,
		const RenderModifiers* mods,
		const TQ3Point3D* centerCoord);

// Submits one trimesh for drawing.
// Arguments transform and mods may be nil.
// Rendering will actually occur in Render_FlushQueue(), after all meshes have been submitted.
// IMPORTANT: the pointers must remain valid until Render_FlushQueue().
void Render_SubmitMesh(
		const TQ3TriMeshData* mesh,
		const TQ3Matrix4x4* transform,
		const RenderModifiers* mods,
		const TQ3Point3D* centerCoord);

#pragma mark -

void Render_Enter2D_Full640x480(void);

void Render_Enter2D_NormalizedCoordinates(float aspect);

void Render_Enter2D_NativeResolution(void);

void Render_Exit2D(void);

#pragma mark -

void Render_DrawFadeOverlay(float opacity);

#pragma mark -

#if RENDERER_DEBUG_DRAW
// Draws a line right away, bypassing the rendering queue.
// Call Render_ResetColor first.
void Render_DrawDebugLine(TQ3Point3D from, TQ3Point3D to);

void Render_SetWireframe(bool enable);
#endif

#pragma mark -

TQ3Area Render_GetAdjustedViewportRect(Rect paneClip, int logicalWidth, int logicalHeight);

TQ3Vector2D FitRectKeepAR(
	int logicalWidth,
	int logicalHeight,
	float displayWidth,
	float displayHeight);
