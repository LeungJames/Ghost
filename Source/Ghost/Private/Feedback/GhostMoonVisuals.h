#pragma once

#include "GhostSurfaceBatch.h"

namespace GhostMoonVisuals
{
	using GhostSlash::FBatch;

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
		FVector Sweep = FVector::ZeroVector;
		TArray<FSample> Samples;
		uint32 Stroke = 0;
		void Sample(const FTransform& Next, double Now, double Last, bool bCut, bool bRecall, bool bConnect);
	};

	struct FContact
	{
		FVector Point, Along, Normal;
		double Start;
		int32 Seed;
		bool bHeavy, bGround = false;
		bool bEmitted = false;
		float Life() const { return bGround ? .52f : bHeavy ? .36f : .23f; }
	};

	/** Captured once at blade passage. Neither camera movement nor a moving victim
	 * can subsequently reposition the opening. */
	struct FRift
	{
		FVector Center, Along, Across;
		float Span, Bend, Width;
		FVector At(float T) const { return Center + Along*(Span*T) + Across*(Bend*T*T); }
	};

	struct FSequence
	{
		double Start = -1., Burst = -1., Cancelled = -1.;
		FVector Center = FVector::ZeroVector;
		FVector Horizontal = FVector::ZeroVector, Vertical = FVector::ZeroVector;
		float Extent = 0.f;
		TWeakObjectPtr<AActor> Target;
		TArray<FRift> Cuts;
		bool bReview = false;
		bool Active() const { return Start >= 0.; }
		void Begin(double Now, FVector Point, AActor* Aim);
		void Cancel(double Now);
		void Shatter(AActor* Owner, double Now, FVector Point);
	};

	struct FState
	{
		FBlade Blades[2];
		TArray<FContact> Hits;
		FBatch Ink, Light, Glass;
		FSequence Sequence;
		uint32 Serial = 0;
		TWeakObjectPtr<AActor> ChargeTarget;
		double LastPose = -1., ExpiringSince = -1., AutoReturnUntil = -1.;
		int32 Seed = 752;
		bool bCut = false, bRecall = false, bHasSurface = false;
	};

	struct FView
	{
		FBatch& Ink;
		FBatch& Light;
		FBatch& Glass;
		FVector Eye, Right, Up;
		FVector Camera;
		double Now;
		float Density, TanHalfFOV;
		void Trail(const FBlade& Blade) const;
		void Edge(const FTransform& Pose, bool bCut, bool bRecall, double ExpiringSince) const;
		void Tether(FVector Origin, FVector Tip, int32 Side, bool bRecall) const;
		void Contact(const FContact& Hit) const;
		float Weave(AActor* Owner, FSequence& Seq, const FBlade* Blades) const;
		void Rift(const FRift& Cut, int32 Seed, float Length, float Width, float Strength, float Flare) const;
		void Prism(FVector At, FVector Ray, float Size, float Roll, float Alpha) const;
	};
}
