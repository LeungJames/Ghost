#pragma once

#include "GhostSurfaceBatch.h"

struct FGhostGrappleVisuals
{
	struct FCast
	{
		FVector Hand, Point, Right, Mover;
		float Charge, Reach, Held, Drag;
		bool bVault, bCaught;
	};

	void Draw(UProceduralMeshComponent* Surface, const FCast& Cast);
	bool Fade(UProceduralMeshComponent* Surface);

private:
	struct FSample
	{
		FVector At, Right;
		double Time;
	};

	void Begin(UProceduralMeshComponent* Surface);
	void Upload(UProceduralMeshComponent* Surface);
	void Link(FVector P, FVector Axis, FVector Radial, float Power);
	void Talon(FVector P, FVector Axis, FVector Radial, float Size, float Grip, float Flash);
	void Snap(FVector At, FVector Axis, FVector Side, FVector Up, float Time, float Size);
	void Wake();

	TArray<FSample, TInlineAllocator<32>> Samples;
	GhostSlash::FBatch Metal, Prism, Light;
	FVector Impact, ImpactAxis, ImpactSide, ImpactUp;
	bool bSnapped = false;
	FVector Camera, Eye, Right, Up;
	double Now;
	float Density, Brilliance;
	bool bFull, bTrails;
};
