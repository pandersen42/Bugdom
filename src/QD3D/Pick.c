// PICK.C
// (C) 2021 Iliyas Jorio
// This file is part of Bugdom. https://github.com/jorio/bugdom

#include "game.h"

#define MAX_TRANSFORMED_POINTS 1024

// Set to 1 to debug pickable quads
#define DRAW_PICKABLE_QUADS 0

/********** CREATE CLICKABLE RECTANGULAR OBJNODE **********/

ObjNode* NewPickableQuad(TQ3Point3D coord, float width, float height, int32_t pickID)
{
	gNewObjectDefinition.genre	= DISPLAY_GROUP_GENRE;
	gNewObjectDefinition.group 	= MODEL_GROUP_ILLEGAL;
	gNewObjectDefinition.slot	= 0;
	gNewObjectDefinition.coord	= coord;
	gNewObjectDefinition.flags	= STATUS_BIT_NULLSHADER | STATUS_BIT_NOZWRITE | STATUS_BIT_HIDDEN;
	gNewObjectDefinition.moveCall = nil;
	gNewObjectDefinition.rot	= 0;
	gNewObjectDefinition.scale = 1.0f;
	ObjNode* quadNode = MakeNewObject(&gNewObjectDefinition);

	TQ3TriMeshData* quadMesh = MakeQuadMesh(1, width, height);
	quadMesh->texturingMode = kQ3TexturingModeOff;
	AttachGeometryToDisplayGroupObject(quadNode, 1, &quadMesh, kAttachGeometry_TransferMeshOwnership);

	UpdateObjectTransforms(quadNode);

	quadNode->IsPickable = true;
	quadNode->PickID = pickID;

#if DRAW_PICKABLE_QUADS
	quadNode->StatusBits &= ~STATUS_BIT_HIDDEN;
#endif

	return quadNode;
}

/********** NUKE ALL PICKABLE OBJNODE **********/

void DisposePickableObjects(void)
{
	ObjNode* node = gFirstNodePtr;
	while (node)
	{
		ObjNode* nextNode = node->NextNode;
		if (node->IsPickable)
			DeleteObject(node);
		node = nextNode;
	}
}

/******************** PICK OBJECT ********************/
//
// INPUT: mouseX, mouseY = point of click in screen space
//
// OUTPUT: TRUE = something got picked
//			pickID = pickID of picked object
//

bool PickObject(int mouseX, int mouseY, int32_t *pickID)
{
	TQ3Point3D transformedPoints[MAX_TRANSFORMED_POINTS];

	TQ3Point3D mouse = {mouseX, mouseY, 0};
	Q3Point3D_Transform(&mouse, &gWindowToFrustum, &mouse);

	for (ObjNode* node = gFirstNodePtr; node; node = node->NextNode)
	{
		if (!node->IsPickable)
			continue;

		TQ3Matrix4x4 nodeTransform;
		Q3Matrix4x4_Multiply(&node->BaseTransformMatrix, &gCameraWorldToFrustumMatrix, &nodeTransform);

		for (int meshID = 0; meshID < node->NumMeshes; meshID++)
		{
			const TQ3TriMeshData* mesh = node->MeshList[meshID];

			GAME_ASSERT(mesh->numPoints <= MAX_TRANSFORMED_POINTS);

			Q3Point3D_To3DTransformArray(mesh->points, &nodeTransform, transformedPoints, mesh->numPoints);

			for (int t = 0; t < mesh->numTriangles; t++)
			{
				const uint32_t* pointIndices = mesh->triangles[t].pointIndices;
				const TQ3Point3D* p0 = &transformedPoints[pointIndices[0]];
				const TQ3Point3D* p1 = &transformedPoints[pointIndices[1]];
				const TQ3Point3D* p2 = &transformedPoints[pointIndices[2]];
				if (IsPointInTriangle(mouse.x, mouse.y, p0->x, p0->y, p1->x, p1->y, p2->x, p2->y))
				{
					*pickID = node->PickID;
					return true;
				}
			}
		}
	}

	return false;
}

/******************** DISABLE PICK ********************/

void DisablePick(int32_t pickID)
{
	for (ObjNode* node = gFirstNodePtr; node; node = node->NextNode)
	{
		if (node->IsPickable && node->PickID == pickID)
			node->IsPickable = false;
	}
}

/******************** GET NODE POSITION ********************/
//
// Finds a point in screen space that's sure to pick this node: the center of its most central triangle.
//

static bool GetNodePosition(const ObjNode* node, TQ3Point2D* position)
{
	static TQ3Point3D transformedPoints[MAX_TRANSFORMED_POINTS];

	TQ3Matrix4x4 nodeTransform;
	Q3Matrix4x4_Multiply(&node->BaseTransformMatrix, &gCameraWorldToFrustumMatrix, &nodeTransform);

	TQ3Point2D min = { 1e6f, 1e6f };
	TQ3Point2D max = { -1e6f, -1e6f };
	TQ3Point2D best = { 0, 0 };
	float bestDistance = 1e12f;
	bool found = false;

	for (int pass = 0; pass < 2; pass++)		// pass 0: get bounds; pass 1: get triangle closest to center
	{
		for (int meshID = 0; meshID < node->NumMeshes; meshID++)
		{
			const TQ3TriMeshData* mesh = node->MeshList[meshID];

			GAME_ASSERT(mesh->numPoints <= MAX_TRANSFORMED_POINTS);

			Q3Point3D_To3DTransformArray(mesh->points, &nodeTransform, transformedPoints, mesh->numPoints);

			if (pass == 0)
			{
				for (int i = 0; i < mesh->numPoints; i++)
				{
					min.x = SDL_min(min.x, transformedPoints[i].x);
					min.y = SDL_min(min.y, transformedPoints[i].y);
					max.x = SDL_max(max.x, transformedPoints[i].x);
					max.y = SDL_max(max.y, transformedPoints[i].y);
				}
				continue;
			}

			for (int t = 0; t < mesh->numTriangles; t++)
			{
				const uint32_t* pointIndices = mesh->triangles[t].pointIndices;
				const TQ3Point3D* p0 = &transformedPoints[pointIndices[0]];
				const TQ3Point3D* p1 = &transformedPoints[pointIndices[1]];
				const TQ3Point3D* p2 = &transformedPoints[pointIndices[2]];

				float x = (p0->x + p1->x + p2->x) / 3.0f;
				float y = (p0->y + p1->y + p2->y) / 3.0f;
				float dx = x - (min.x + max.x) * .5f;
				float dy = y - (min.y + max.y) * .5f;
				float distance = dx*dx + dy*dy;

				if (distance < bestDistance)
				{
					bestDistance = distance;
					best = (TQ3Point2D) { x, y };
					found = true;
				}
			}
		}
	}

	// Go from the frustum back to the window
	position->x = (best.x - gWindowToFrustum.value[3][0]) / gWindowToFrustum.value[0][0];
	position->y = (best.y - gWindowToFrustum.value[3][1]) / gWindowToFrustum.value[1][1];

	return found;
}

/******************** GET PICK POSITION ********************/

bool GetPickPosition(int32_t pickID, TQ3Point2D* position)
{
	for (const ObjNode* node = gFirstNodePtr; node; node = node->NextNode)
	{
		if (node->IsPickable && node->PickID == pickID)
			return GetNodePosition(node, position);
	}

	return false;
}

/******************** FIND PICK IN DIRECTION ********************/
//
// Finds the pickable object that's closest to a point in screen space, going in a given direction.
//

bool FindPickInDirection(TQ3Point2D from, float dx, float dy, int32_t* pickID)
{
	float length = sqrtf(dx*dx + dy*dy);
	float bestCost = 1e12f;
	bool found = false;

	int32_t currentPick = -1;
	bool isOnPick = PickObject((int) from.x, (int) from.y, &currentPick);

	for (const ObjNode* node = gFirstNodePtr; node; node = node->NextNode)
	{
		if (!node->IsPickable || (isOnPick && node->PickID == currentPick))
			continue;

		TQ3Point2D position;
		if (!GetNodePosition(node, &position))
			continue;

		float x = position.x - from.x;
		float y = position.y - from.y;
		float along = (x*dx + y*dy) / length;
		float across = fabsf(x*dy - y*dx) / length;

		// Skip objects that aren't really in this direction
		if (along <= 0 || across > along * 3.0f)
			continue;

		// Prefer objects that are straight ahead
		float cost = along + across * 2.0f;
		if (cost < bestCost)
		{
			bestCost = cost;
			*pickID = node->PickID;
			found = true;
		}
	}

	return found;
}
