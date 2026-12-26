//
// pick.h
//

ObjNode* NewPickableQuad(TQ3Point3D	coord, float width, float height, int32_t pickID);

void DisposePickableObjects(void);

bool PickObject(int mouseX, int mouseY, int32_t *pickID);
void DisablePick(int32_t pickID);
bool GetPickPosition(int32_t pickID, TQ3Point2D* position);
bool FindPickInDirection(TQ3Point2D from, float dx, float dy, int32_t* pickID);

