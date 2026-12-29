#include "AI/GhostRivalProfile.h"

#include "Animation/AnimSequence.h"
#include "UObject/ConstructorHelpers.h"

UGhostRivalProfile::UGhostRivalProfile()
{
	PursuitOpeners = {TEXT("Rival.Probe"), TEXT("Rival.Quick"), TEXT("Rival.Rush"), TEXT("Rival.Chase")};
	FirstPursuit = {420.f, 125.f, 900.f, .55f, 100.f, .75f};
	SecondPursuit = {480.f, 120.f, 1050.f, .60f, 110.f, .90f};
	SecondEscape = {5.f, 3.5f, .95f, 220.f, 320.f};

	// Use root-locked clips so the capsule owns the entire recoil, even at a wall.
	static ConstructorHelpers::FObjectFinder<UAnimSequence> Light(TEXT("/Game/Combat/Animations/AS_Hit_F_Seq_Locked"));
	static ConstructorHelpers::FObjectFinder<UAnimSequence> Left(TEXT("/Game/Combat/Animations/AS_Hit_L_Seq_Locked"));
	static ConstructorHelpers::FObjectFinder<UAnimSequence> Right(TEXT("/Game/Combat/Animations/AS_Hit_R_Seq_Locked"));
	static ConstructorHelpers::FObjectFinder<UAnimSequence> Heavy(TEXT("/Game/Combat/Animations/AS_Hit_Large_F_Seq_Locked"));

	DefaultDeflection.Clip = Light.Object;
	auto Add = [this](FName ID, UAnimSequence* Clip, float Distance, float Travel, float Stun, float Cost)
		-> FGhostDeflection&
	{
		auto& Reaction = Deflections.Add(ID);
		Reaction.Clip = Clip;
		Reaction.Distance = Distance;
		Reaction.TravelSeconds = Travel;
		Reaction.StunSeconds = Stun;
		Reaction.PostureCost = Cost;
		return Reaction;
	};
	Add(TEXT("Rival.Probe"),   Light.Object,  20.f, .12f, .40f, 12.f);
	Add(TEXT("Rival.Double"),  Light.Object,  30.f, .15f, .50f, 15.f);
	Add(TEXT("Rival.ReturnL"), Right.Object,  40.f, .16f, .60f, 20.f);
	Add(TEXT("Rival.ReturnR"), Left.Object,   40.f, .16f, .60f, 20.f);
	Add(TEXT("Rival.Quick"),   Left.Object,   45.f, .17f, .60f, 18.f);
	Add(TEXT("Rival.Delay"),   Heavy.Object,  65.f, .20f, .80f, 28.f);
	Add(TEXT("Rival.Rush"),    Heavy.Object,  80.f, .23f, .90f, 35.f);
	Add(TEXT("Rival.Mirror"),  Heavy.Object, 100.f, .26f, 1.5f, 40.f);
	Add(TEXT("Rival.Triple"),  Heavy.Object,  70.f, .21f, .85f, 30.f).bFinalOnly = true;
}
