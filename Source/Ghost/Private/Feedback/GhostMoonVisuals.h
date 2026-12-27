#pragma once

#include "GhostSurfaceBatch.h"

namespace GhostMoonVisuals
{
	using GhostSlash::FBatch;
	constexpr float Converge = .105f;

	struct FSample
	{
		FVector Center, Tip[2];
		double Start;
		uint32 Stroke;
		bool bRecall;
		float Life() const { return bRecall ? .205f : .135f; }
	};

	struct FBlade
	{
		FTransform Pose = FTransform::Identity;
		TArray<FSample> Samples;
		uint32 Stroke = 0;
		void Sample(const FTransform& Next, double Now, double Last, bool bCut, bool bRecall, bool bConnect);
	};

	struct FContact
	{
		FVector Point;
		double Start;
		int32 Seed;
		bool bBurst;
		bool bEmitted = false;
		float Life() const { return bBurst ? .51f : .24f; }
	};

	struct FState
	{
		FBlade Blades[2];
		TArray<FContact> Hits;
		FBatch Ink, Light;
		double LastPose = -1., ExpiringSince = -1.;
		int32 Seed = 752;
		bool bCut = false, bRecall = false, bHasSurface = false;
	};

	struct FView
	{
		FBatch& Ink;
		FBatch& Light;
		FVector Eye, Right, Up;
		double Now;
		float Density;
		void Trail(const FBlade& Blade) const;
		void Edge(const FTransform& Pose, bool bCut, bool bRecall, double ExpiringSince) const;
		void Tether(FVector Origin, FVector Tip, int32 Side, bool bRecall) const;
		void Contact(const FContact& Hit) const;
	};
}
