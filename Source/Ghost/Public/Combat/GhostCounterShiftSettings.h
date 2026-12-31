#pragma once

#include "CoreMinimal.h"

// Unpaused real seconds. Neither combat dilation nor montage play rate drives the handoff.
struct FGhostCounterShiftSettings
{
	static constexpr float Duration = .480f;
	static constexpr float Dissolve = .055f;
	static constexpr float Dispersed = .145f;
	static constexpr float Cross = .46f * Duration;
	static constexpr float Gather = .310f;
	static constexpr float Reveal = .425f;
	static constexpr float WorldRate = .16f;
};

// Quadratic lane with a fixed arc-length table. Distances are normalised so
// camera framing, strands and detached droplets follow the same bend.
struct FGhostShiftPath
{
	static constexpr int32 Steps = 40;
	FVector Start, End, Control;
	float Width = 1.f;
	float Lengths[Steps+1] = {};

	FVector At(float T) const
	{
		return FMath::Lerp(FMath::Lerp(Start,Control,T),FMath::Lerp(Control,End,T),T);
	}

	void Measure()
	{
		FVector Previous = Start;
		for (int32 I=1; I<=Steps; ++I)
		{
			const FVector Next = At(float(I)/Steps);
			Lengths[I] = Lengths[I-1] + FVector::Distance(Previous,Next);
			Previous = Next;
		}
	}

	float Parameter(float Distance) const
	{
		const float AtLength = FMath::Clamp(Distance,0.f,1.f)*Lengths[Steps];
		int32 Low = 0, High = Steps;
		while (High > Low+1)
		{
			const int32 Mid = (Low+High)/2;
			if (Lengths[Mid] < AtLength) Low = Mid;
			else High = Mid;
		}
		return (Low + (AtLength-Lengths[Low])/FMath::Max(.001f,Lengths[High]-Lengths[Low]))/Steps;
	}

	FVector Tangent(float T) const
	{
		return FMath::Lerp(Control-Start,End-Control,T).GetSafeNormal(UE_SMALL_NUMBER,FVector::ForwardVector);
	}
};
