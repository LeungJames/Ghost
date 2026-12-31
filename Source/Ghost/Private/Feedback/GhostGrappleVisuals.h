#pragma once

#include "GhostSurfaceBatch.h"

struct FGhostGrappleVisuals
{
	struct FCast
	{
		FVector Hand, Point, Right, Mover;
		float Charge, Reach, Held, Drag;
		bool bChase, bCaught, bDeflected, bLarge;
		const class UGhostHandShape* Shape;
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
	void Grasp(const FCast& Cast, FVector Center, FVector Axis, FVector Side, FVector Vertical, float Scale, float Grip, float Opacity);
	void Stream(const FCast& Cast, FVector Wrist, FVector Side, FVector Vertical, float Scale, float Opacity);
	void Snap(FVector At, FVector Axis, FVector Side, FVector Up, float Time, float Size);
	void Wake();

	TArray<FSample, TInlineAllocator<32>> Samples;
	GhostSlash::FBatch Silk, Prism, Light;
	TArray<FVector> Normals;
	FVector Impact, ImpactAxis, ImpactSide, ImpactUp;
	bool bSnapped = false;
	FVector Camera, Eye, Right, Up;
	double Now;
	float Density, Brilliance;
	bool bFull, bTrails;
};
