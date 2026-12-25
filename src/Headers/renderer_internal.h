//
// renderer_internal.h
// Shared by RendererCommon.c and the graphics API backends. Game code should include renderer.h instead.
//

#pragma once

#include "renderer.h"

typedef struct MeshQueueEntry
{
	const TQ3TriMeshData*	mesh;
	const TQ3Matrix4x4*		transform;	// may be NULL
	const RenderModifiers*	mods;		// never NULL
	float					depth;		// used to determine draw order
	bool					meshIsTransparent;
} MeshQueueEntry;

#define MESHQUEUE_MAX_SIZE 4096

extern	MeshQueueEntry*		gMeshQueuePtrs[MESHQUEUE_MAX_SIZE];
extern	int					gMeshQueueSize;
extern	bool				gFrameStarted;

// Backends must call this in Render_InitState.
void RenderQueue_Init(void);

// Backends must call this in Render_StartFrame.
void RenderQueue_StartFrame(void);

// Backends must call this in Render_FlushQueue, before going through gMeshQueuePtrs.
void RenderQueue_Sort(void);
