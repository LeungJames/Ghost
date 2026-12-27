#include "Feedback/GhostWeaponFXComponent.h"
#include "Combat/GhostCombatComponent.h"
#include "GameFramework/Character.h"
#include "Components/SkeletalMeshComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Materials/MaterialInterface.h"
#include "Kismet/GameplayStatics.h"
#include "ProceduralMeshComponent.h"

namespace GhostSlash
{
	// All geometry for a layer is batched. The mesh stays in world space, so a
	// lunge or a hit cannot drag old samples or impact particles with the sword.
	struct FBatch
	{
		TArray<FVector> V;
		TArray<FColor> C;
		TArray<int32> Indices;

		void Point(FVector P, FLinearColor Color, float Opacity)
		{
			V.Add(P);
			Color.A = FMath::Clamp(Opacity, 0.f, 1.f);
			C.Add(Color.ToFColor(false));
		}
		void Bridge(int32 Width)
		{
			const int32 A = V.Num() - Width * 2;
			for (int32 J = A; J < A + Width - 1; ++J)
				Indices.Append({J,J+Width,J+1,J+1,J+Width,J+Width+1});
		}
		void Halo(FVector P, FVector Right, FVector Up, FLinearColor Color, float Alpha)
		{
			const int32 Center = V.Num();
			Point(P, Color, Alpha);
			for (int32 I = 0; I <= 24; ++I)
			{
				const float Angle = UE_TWO_PI * I / 24;
				const FVector D = Right * FMath::Cos(Angle) + Up * FMath::Sin(Angle);
				Point(P + D*.26, Color, Alpha*.56f);
				Point(P + D*.58, Color, Alpha*.12f);
				Point(P + D, Color, 0);
				if (!I) continue;
				Indices.Append({Center, V.Num()-6, V.Num()-3});
				Bridge(3);
			}
		}
		void Star(FVector P, FVector Ray, FVector Cross, FLinearColor Color, float Alpha)
		{
			const int32 A = V.Num();
			Point(P,Color,Alpha);
			Point(P-Ray,Color,0);
			Point(P+Cross,Color,0);
			Point(P+Ray,Color,0);
			Point(P-Cross,Color,0);
			Indices.Append({A,A+1,A+2,A,A+2,A+3,A,A+3,A+4,A,A+4,A+1});
		}
		void Apply(UProceduralMeshComponent* Mesh, int32 Layer)
		{
			if (Indices.IsEmpty()) Mesh->ClearMeshSection(Layer);
			else Mesh->CreateMeshSection(Layer, V, Indices, {}, {}, C, {}, false);
		}
	};
}

void UGhostWeaponFXComponent::DrawSurface()
{
	const auto& Style = Combat->CurrentSet()->Style;
	if (!Style.Slash || !Style.Glow) return;
	if (!Surface)
	{
		Surface = NewObject<UProceduralMeshComponent>(GetOwner());
		Surface->SetCastShadow(false);
		Surface->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Surface->SetGenerateOverlapEvents(false);
		Surface->SetCanEverAffectNavigation(false);
		Surface->SetMaterial(0, Style.Slash);
		Surface->SetMaterial(1, Style.Glow);
		Surface->SetTranslucentSortPriority(2);
		Surface->RegisterComponent();
	}
	GhostSlash::FBatch Ink, Light;
	const FLinearColor EdgeColor = FMath::Lerp(Style.Tint, FLinearColor::White, .45f);
	const FLinearColor Core = Style.Tint * Style.Tint * Style.Tint;
	const float Duration = FMath::Max(.01f, Swing.TrailSeconds);
	// A thin ribbon follows exactly the evaluated blade even if the primary arc is off.
	for (int32 I = 0; I < Trail.Num(); ++I)
	{
		const FEdge& Edge = Trail[I];
		const float A = FMath::Square(1.f - Edge.Age / Duration);
		const float Fade = A * FMath::Min(1.f, I / 2.f);
		Ink.Point(FMath::Lerp(Edge.Base,Edge.Tip,.48), Style.Tint, 0);
		Ink.Point(FMath::Lerp(Edge.Base,Edge.Tip,.91), Style.Tint, Fade * .33f);
		Ink.Point(Edge.Tip, EdgeColor, Fade * .75f);
		if (I) Ink.Bridge(3);
	}
	if (ArcAge >= 0)
	{
		const float Age = ArcAge / Duration;
		const float Alpha = 1.f - FMath::SmoothStep(.34f,1.f,Age);
		const float Head = FMath::Min(1.f, .45f + Age * 2.65f);
		const float Tail = FMath::Max(0.f, Age * 1.16f - .57f);
		const float Radius = Swing.ReachScale * 141.f * OwnerCharacter->GetMesh()->GetComponentScale().GetAbsMax();
		// Tapered fan, split luminous edge and a few torn filaments. Axis follows
		// the attack plane from the move asset. Shape is independent of hit radius.
		for (int32 I = 0; I <= 54; ++I)
		{
			const float T = I / 54.f, U = FMath::Lerp(Tail,Head,T);
			const float Phi = (U - .5f) * 3.48f;
			const FVector Radial = Forward * FMath::Cos(Phi) + Side * FMath::Sin(Phi);
			const float Weight = FMath::Sin(UE_PI * T);
			const float Width = Swing.Width * Weight * (.60f + .65f*T);
			const float R = Radius * (.92f + .095f * Weight) + Age * 10;
			const FVector Tip = ArcOrigin + Radial * R;
			const float Noise = FMath::Sin(89*U + Age*28) * FMath::Cos(27*U - Age*13);
			const float A = Alpha * FMath::Min(1.f,Weight * 5);
			Ink.Point(Tip - Radial*Width*(1.1 + .24*Noise), Core, 0);
			Ink.Point(Tip - Radial*Width*.64, Core, A*.42f);
			Ink.Point(Tip - Radial*Width*.27, Style.Tint, A*.85f);
			Ink.Point(Tip - Radial*Width*.09, EdgeColor, A);
			Ink.Point(Tip, FLinearColor::White, A);
			Ink.Point(Tip + Radial*3, Style.Tint, 0);
			Light.Point(Tip - Radial*Width*.50, Style.Tint, 0);
			Light.Point(Tip, EdgeColor, A*.84f);
			Light.Point(Tip + Radial*9, Style.Tint, 0);
			if (I) { Ink.Bridge(6); Light.Bridge(3); }
		}
		for (int32 K = 0; K < 9; ++K)
		{
			const float Begin = FMath::Frac(.371f * K + .35f*Age);
			for (int32 I = 0; I <= 14; ++I)
			{
				const float T = I/14.f, U = FMath::Lerp(Tail,Head,Begin + T*.31f);
				const float Phi = (U-.5f)*3.48f;
				const FVector Radial = Forward * FMath::Cos(Phi) + Side * FMath::Sin(Phi);
				const FVector P = ArcOrigin + Radial * (Radius + 12.f - K*6.f + Age * 22.f + 5.f*T);
				const float A = Alpha * FMath::Sin(T*UE_PI) * (1.f - FMath::SmoothStep(.94f,1.05f,U));
				Light.Point(P, Style.Tint, A);
				Light.Point(P + Radial * (1.9f*A), EdgeColor, A);
				if (I) Light.Bridge(2);
			}
		}
	}
	auto* Cam = UGameplayStatics::GetPlayerCameraManager(this, 0);
	const FVector ToView = Cam ? -Cam->GetCameraRotation().Vector() : -GetOwner()->GetActorForwardVector();
	const FVector Right = FVector::CrossProduct(FVector::UpVector, ToView).GetSafeNormal();
	const FVector Up = FVector::CrossProduct(ToView, Right).GetSafeNormal();
	const FLinearColor Ice(.43f,.94f,1.f);
	for (const FContact& Hit : Contacts)
	{
		const float Age = Hit.Age, S = Hit.Size;
		const FVector P = Hit.Origin + ToView*6;
		const FLinearColor Gold = Hit.Color;
		const float Pulse = 1.f - FMath::SmoothStep(.024f,.114f,Age);
		const FVector Axis = FVector::VectorPlaneProject(Hit.Direction,ToView).GetSafeNormal(UE_SMALL_NUMBER,Right);
		const FVector Perp = ToView.Cross(Axis);
		Light.Halo(P, Right*58*S, Up*58*S, Gold, Pulse);
		Light.Star(P, Axis*96*S, Perp*9*S, FLinearColor::White, Pulse);
		Light.Star(P, Perp*64*S, Axis*7*S, FLinearColor::White, Pulse);
		FRandomStream Rand(870);
		for (int32 I=0; I < 26; ++I)
		{
			const FVector Dir = Axis.RotateAngleAxis(Rand.FRandRange(-180,180), ToView);
			const float Speed = Rand.FRandRange(190,740), End = Rand.FRandRange(.10f,.27f);
			const float Life = Age / End;
			if (Life >= 1.f) continue;
			const FVector At = P + Dir*(S*Speed*(Age+.018f)) - FVector::UpVector*(Age*Age*400);
			const FVector Cross = ToView.Cross(Dir);
			const FVector Ray = Dir * (S * (1.f-Life) * (6 + Speed*.038f));
			const FLinearColor Hue = I%5 ? Gold : Ice;
			Ink.Star(At,Ray,Cross*2.6f*S,Hue,1-Life);
			Light.Star(At,Ray*.88,Cross*1.3f*S,FLinearColor::White,1-Life);
		}
		if (Hit.Ring > 0)
		{
			const float T = FMath::Min(1.f,Age/.26f);
			for (int32 I=0; I<=64; ++I)
			{
				const float Phi = I * UE_TWO_PI/64;
				const FVector Dir = Hit.Ground ? FVector(FMath::Cos(Phi),FMath::Sin(Phi),0)
					: Right*FMath::Cos(Phi) + Up*FMath::Sin(Phi);
				const FVector At = P + Dir * (Hit.Ring * (1-FMath::Square(1-T)));
				Light.Point(At - Dir*23,Style.Tint,0);
				Light.Point(At,Ice,1-T);
				Light.Point(At + Dir*3,Ice,0);
				if (I) Light.Bridge(3);
			}
		}
	}
	Ink.Apply(Surface,0);
	Light.Apply(Surface,1);
	bHasGeometry = !Ink.Indices.IsEmpty() || !Light.Indices.IsEmpty();
}
