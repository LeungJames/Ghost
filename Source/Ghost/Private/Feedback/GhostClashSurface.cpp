#include "Feedback/GhostClashFeedbackComponent.h"

#include "Camera/PlayerCameraManager.h"
#include "Characters/GhostCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Feedback/GhostClashProfile.h"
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
		const float Flash = 1.f - FMath::SmoothStep(.022f,.106f,Age);
		Light.Halo(P, Axis*62, Side*47, Gold, Flash);
		Light.Star(P, Axis*115, Side*8, FLinearColor::White, Flash);
		Light.Star(P, Side*73, Axis*5, FLinearColor::White, Flash);
		FRandomStream Rand(321);
		for (int32 I = 0; I < 38; ++I)
		{
			const FVector Dir = Axis.RotateAngleAxis(Rand.FRandRange(-48,48), ToView) * (I%5 ? 1 : -1);
			const float Speed = Rand.FRandRange(195,820), Life = Age / Rand.FRandRange(.11f,.32f);
			if (Life >= 1.f) continue;
			const FVector At = P + Dir * (Speed * (Age+.014f)) - FVector::UpVector*(Age*Age*425);
			const FVector Ray = Dir * ((7 + Speed*.042f) * (1-Life));
			const FVector Cross = ToView.Cross(Dir);
			Ink.Star(At, Ray, Cross*3, Gold, 1-Life);
			Light.Star(At, Ray*.89, Cross*1.5, I%3 ? Gold : FLinearColor::White, 1-Life);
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
		Surface->SetTranslucentSortPriority(5);
		Surface->RegisterComponent();
	}
	const auto* Player = Cast<APlayerController>(Hero->GetController());
	const FQuat View = Player && Player->PlayerCameraManager
		? Player->PlayerCameraManager->GetCameraRotation().Quaternion() : Hero->GetActorQuat();
	const FVector ToView = -View.GetForwardVector(), Right = View.GetRightVector(), Up = View.GetUpVector();
	GhostSlash::FBatch Ink, Light;
	if (ClashAge >= 0.f)
	{
		// A head-on guard can put the contact behind the player. Bring just the
		// flash forward along its sightline without shifting the ground ripple.
		const FVector Eye = Player && Player->PlayerCameraManager
			? (Player->PlayerCameraManager->GetCameraLocation()-Center).GetSafeNormal(UE_SMALL_NUMBER, ToView) : ToView;
		const FVector Offset = Hero->GetActorLocation() - Center;
		const float Cover = Hero->GetSimpleCollisionRadius();
		const double Lift = FVector::VectorPlaneProject(Offset,Eye).SizeSquared() < FMath::Square(Cover)
			? FMath::Clamp(Offset.Dot(Eye) + Cover, 9., 2.0*Cover + 9.) : 9.;
		const FVector P = Center + Eye*Lift;
		const FVector Axis = FVector::VectorPlaneProject(Direction,ToView).GetSafeNormal(UE_SMALL_NUMBER,Right);
		GhostClash::Spray(Ink, Light, P, Axis, ToView, Profile->Sparks, ClashAge);
		const float Fade = FMath::Max(0.f, 1.f - ClashAge / .22f);
		const float Radius = Profile->RingRadius * (1.f - Fade*Fade);
		Light.Ring(P, Right, Up, Radius, 14.f, Profile->Sparks, FLinearColor(1.f,.86f,.48f), Fade);
		if (bFistClash)
			Light.Ring(P, Right, Up, Radius*.68f, 10.f, Profile->Fists, FLinearColor::White, Fade);
		if (bShatter)
			GhostClash::Shatter(Ink, Light, BreakPoint, Right, ToView, Profile->Sparks, ClashAge);
	}

	// The small pause cue travels with the weapon. The impact itself stays in world space.
	const bool bCue = CueAge >= 0.f;
	if (bCue || (ClashAge >= 0.f && ClashAge < .17f))
	{
		const float T = bCue ? CueAge / Profile->PauseCueSeconds : ClashAge / .17f;
		const float Fade = 1.f - FMath::SmoothStep(.22f,1.f,T);
		if (bCue ? bFistCue : bFistClash)
		{
			const float Size = bCue ? 10.f : 32.f;
			for (const FName Bone : {FName(TEXT("hand_l")), FName(TEXT("hand_r"))})
			{
				const FVector At = Hero->GetMesh()->GetSocketLocation(Bone) + ToView*8;
				Light.Halo(At, Right*Size, Up*Size, Profile->Fists, Fade*.58f);
				Light.Star(At, Right*Size, Up*(Size*.21f), FLinearColor::White, Fade);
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
	Ink.Apply(Surface,0);
	Light.Apply(Surface,1);
}
