#include "Combat/GhostCommandInputComponent.h"

void UGhostCommandInputComponent::Record(FVector2D Axis, double Now, const FGhostCommandTiming& Timing)
{
	// A double tap needs a neutral sample. A reversal may cross zero between two ticks.
	if (Axis.SizeSquared() <= FMath::Square(Timing.Neutral))
	{
		Held = 0;
		return;
	}
	if (FMath::Abs(Axis.X) > FMath::Abs(Axis.Y) && FMath::Abs(Axis.X) >= Timing.Engage)
	{
		ResetHistory();
		return;
	}
	if (FMath::Abs(Axis.Y) < Timing.Engage) return;
	const int8 Edge = Axis.Y > 0 ? 1 : -1;
	if (Held == Edge) return;

	const double Gap = Now - LastPress;
	Gesture = EGhostTechnique::Normal;
	if (Edge > 0 && Gap > 0.)
	{
		if (Previous > 0 && Gap <= Timing.DoubleTap) Gesture = EGhostTechnique::ForwardForward;
		if (Previous < 0 && Gap <= Timing.Reverse) Gesture = EGhostTechnique::BackForward;
	}
	Previous = Held = Edge;
	LastPress = Now;
}

EGhostTechnique UGhostCommandInputComponent::Consume(double Now, const FGhostCommandTiming& Timing)
{
	const auto Result = Now >= LastPress && Now - LastPress <= Timing.ButtonGrace ? Gesture : EGhostTechnique::Normal;
	ResetHistory();
	return Result;
}

void UGhostCommandInputComponent::ResetHistory()
{
	// A still-held stick must not create a new press after hit, lock change or consumption.
	Previous = 0;
	Gesture = EGhostTechnique::Normal;
}
