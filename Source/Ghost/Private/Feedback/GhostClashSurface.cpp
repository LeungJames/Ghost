#include "Feedback/GhostClashFeedbackComponent.h"

#include "Camera/PlayerCameraManager.h"
#include "Characters/GhostCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "Feedback/GhostClashProfile.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "GameFramework/PlayerController.h"
#include "GhostSurfaceBatch.h"
#include "Materials/MaterialInterface.h"

namespace GhostClash
{
	using GhostSlash::FBatch;

	// Four out of five streaks follow the reflected cut. Rebuild from the same
	// seed and age so their travel is independent of frame rate and hit stop.
	static void Spray(FBatch& Ink, FBatch& Light, FVector P, FVector Axis, FVector ToView,
		FLinearColor Gold, float Age)
	{
		const FVector Side = ToView.Cross(Axis);
		const float Flash = 1.f - FMath::SmoothStep(.035f,.126f,Age);
		const FVector Glint = (Side*.82 + Axis*.57);
		const FVector CrossGlint = ToView.Cross(Glint);
		Light.Star(P, Axis*142, Side*7, FLinearColor::White, Flash);
		Light.Star(P, Glint*86, CrossGlint*4.8, FLinearColor::White, Flash);
		Light.Star(P+Axis*12, Axis*65, Side*29, Gold, Flash*.58f);
		Light.Star(P, CrossGlint*112, Glint*1.7, FLinearColor::White, Flash);
		FRandomStream Rand(321);
		const int32 Count = 12 + FMath::RoundToInt(74.f*GhostFeedback::ParticleScale());
		for (int32 I = 0; I < Count; ++I)
		{
			const FVector Direction = Axis.RotateAngleAxis(Rand.FRandRange(-59,59), ToView) * (I%5 ? 1 : -1);
			const FVector Dir = (Direction + ToView*Rand.FRandRange(-.47f,.58f)).GetSafeNormal();
			const float Speed = Rand.FRandRange(264,1050), Life = Age / Rand.FRandRange(.11f,.32f);
			if (Life >= 1.f) continue;
			const FVector At = P + Dir * (Speed * (Age+.031f)) - FVector::UpVector*(Age*Age*425);
			const FVector Ray = Dir * ((5 + Speed*.04f) * (1-Life));
			const FVector Cross = ToView.Cross(Dir);
			Ink.Star(At, Ray, Cross*2.2, Gold, 1-Life);
			Light.Star(At, Ray*.92, Cross*1.42, I%3 ? Gold : FLinearColor::White, 1-Life);
		}
	}

	static void Shatter(FBatch& Ink, FBatch& Light, FVector P, FVector Right, FVector ToView,
		FLinearColor Gold, float Age)
	{
		FRandomStream Rand(1687);
		for (int32 I = 0; I < 21; ++I)
		{
			const FVector Dir = Right.RotateAngleAxis(Rand.FRandRange(-180,180), ToView);
			const float Speed = Rand.FRandRange(170,460), End = Rand.FRandRange(.23f,.46f);
			const float Spin = Rand.FRandRange(-810,810), Size = Rand.FRandRange(4,14);
			if (Age >= End) continue;
			const float Fade = 1.f - FMath::SmoothStep(.28f,1.f,Age / End);
			const FVector At = P + Dir * (Speed * (Age+.05f)) + FVector::UpVector*(Age*(143-550*Age));
			const FVector Tip = Dir.RotateAngleAxis(Spin * Age, ToView) * Size;
			const FVector Side = ToView.Cross(Tip) * .32;
			const int32 First = Ink.V.Num();
			Ink.Point(At + Tip, FLinearColor::White, Fade);
			Ink.Point(At - Tip - Side, Gold, Fade);
			Ink.Point(At - Tip*.42 + Side, Gold, Fade*.37f);
			Ink.Indices.Append({First, First+1, First+2});
			Light.Star(At, Tip, Side, FLinearColor::White, Fade * .73f);
		}
	}
}

void UGhostClashFeedbackComponent::DrawSurface(float ClashAge, float CueAge)
{
	if (!Profile->Ink || !Profile->Glow) return;
	if (!Surface)
	{
		Surface = NewObject<UProceduralMeshComponent>(Hero, NAME_None, RF_Transient);
		Surface->SetCastShadow(false);
		Surface->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Surface->SetGenerateOverlapEvents(false);
		Surface->SetCanEverAffectNavigation(false);
		Surface->SetMaterial(0, Profile->Ink);
		Surface->SetMaterial(1, Profile->Glow);
		Surface->SetMaterial(2, GhostFeedback::Glass());
		Surface->SetTranslucentSortPriority(5);
		Surface->RegisterComponent();
	}
	const auto* Player = Cast<APlayerController>(Hero->GetController());
	const FQuat View = Player && Player->PlayerCameraManager
		? Player->PlayerCameraManager->GetCameraRotation().Quaternion() : Hero->GetActorQuat();
	const FVector ToView = -View.GetForwardVector(), Right = View.GetRightVector(), Up = View.GetUpVector();
	GhostSlash::FBatch Ink, Light, Prism;
	if (!Bursts.IsEmpty())
	{
		DrawGuards(Ink,Light,Prism,ToView,Right,Up);
		for (const auto& Burst : Bursts)
			if (Burst.bShatter && GhostFeedback::Contact())
				GhostClash::Shatter(Ink,Light,Burst.ShatterAt,Right,ToView,Profile->Sparks,
					float(GetWorld()->GetAudioTimeSeconds()-Burst.Start));
	}
	if (ClashAge >= 0.f && GhostFeedback::Contact())
	{
		const FVector Axis = FVector::VectorPlaneProject(Direction,ToView).GetSafeNormal(UE_SMALL_NUMBER,Right);
		GhostClash::Spray(Ink, Light, Center, Axis, ToView, Profile->Sparks, ClashAge);
		if (bShatter)
			GhostClash::Shatter(Ink, Light, BreakPoint, Right, ToView, Profile->Sparks, ClashAge);
	}

	// The small pause cue travels with the weapon. The impact itself stays in world space.
	const bool bCue = CueAge >= 0.f;
	if (bCue || (ClashAge >= 0.f && ClashAge < .17f && GhostFeedback::Contact()))
	{
		const float T = bCue ? CueAge / Profile->PauseCueSeconds : ClashAge / .17f;
		const float Fade = 1.f - FMath::SmoothStep(.22f,1.f,T);
		if (bCue ? bFistCue : bFistClash)
		{
			const float Size = bCue ? 10.f : 21.f;
			const FVector Left = Hero->GetMesh()->GetSocketLocation(TEXT("hand_l"));
			const FVector Other = Hero->GetMesh()->GetSocketLocation(TEXT("hand_r"));
			for (const FName Bone : {FName(TEXT("hand_l")), FName(TEXT("hand_r"))})
			{
				if (!bCue && (Bone == TEXT("hand_l")) != (FVector::DistSquared(Center,Left) < FVector::DistSquared(Center,Other))) continue;
				const FVector At = Hero->GetMesh()->GetSocketLocation(Bone) + ToView*8;
				Light.Star(At, Right*Size, Up*(Size*.21f), Profile->Fists, Fade);
				Light.Star(At, Up*Size, Right*(Size*.13f), FLinearColor::White, Fade);
			}
		}
		else if (const auto* Sword = Hero->GetSword(); Sword && Sword->IsVisible() && Combat->CurrentSet())
		{
			const auto* Set = Combat->CurrentSet();
			const FVector Base = Sword->GetComponentTransform().TransformPosition(Set->BladeBase) + ToView*3;
			const FVector Tip = Sword->GetComponentTransform().TransformPosition(Set->BladeTip) + ToView*3;
			const FVector Side = ToView.Cross(Tip-Base).GetSafeNormal(UE_SMALL_NUMBER, Right);
			const FVector Mid = (Tip + Base)*.5;
			Light.Star(Mid, (Tip-Base)*.6, Side*(bCue ? 4.f : 10.f), Profile->Blade, Fade);
			Light.Star(Mid, (Tip-Base)*.53, Side*1.2, FLinearColor::White, Fade);
			const FVector Glint = FMath::Lerp(Base, Tip, .2f + .8f*T);
			Light.Star(Glint, Side*(bCue ? 12.f : 24.f), (Tip-Base)*.05, Profile->Blade, Fade);
		}
	}
	Ink.Apply(Surface,0,3);
	Light.Apply(Surface,1,4);
	if (Surface->GetMaterial(2)) Prism.Apply(Surface,2,5);
}
