#pragma once

#include "GhostSurfaceBatch.h"

namespace GhostBriarVisuals
{
// The flower and its visitors share the ring's world-space mesh and materials.
struct FGarden
{
	GhostSlash::FBatch& Ink;
	GhostSlash::FBatch& Glow;
	FVector Eye, Right, Up;
	float Density;
	bool bDetail;

	void Flower(FVector Root, float Radius, float Age) const;
	void Emergence(FVector Root, FVector Facing, float Age) const;
	void Flutter(FVector P, FVector Direction, float Size, float Phase, float Alpha) const;
};
}
