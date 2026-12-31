#include "Feedback/GhostRivalVisualComponent.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostGuardComponent.h"
#include "Combat/GhostThreat.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GhostSurfaceBatch.h"

namespace GhostRivalArc
{
	using GhostSlash::FBatch;
	static const FLinearColor Ash(.008f,.011f,.021f);
	static const FLinearColor Silver(.57f,.67f,.77f);
	static const FLinearColor Pearl(.94f,.97f,1.f);

	static void Line(FBatch& Layer, FVector A, FVector B, FVector Eye, float Width, FLinearColor Tint, float Alpha)
	{
		const FVector V = (B-A).Cross(Eye).GetSafeNormal()*Width;
		for (const FVector P : {A,B})
		{
			Layer.Point(P-V,Tint,0);
			Layer.Point(P,Tint,Alpha);
			Layer.Point(P+V,Tint,0);
		}
		Layer.Bridge(3);
	}

	// Two separate arcs leave a visible gap at the crown. Breaking the stance
	// separates them and drives them out along the impact normal.
	static void Crescent(FBatch& Body, FBatch& Light, FVector Center, FVector Side, FVector Up,
		float Radius, float Alpha, float Open)
	{
		for (int32 Sign : {-1,1})
		{
			for (int32 I=0; I<=24; ++I)
			{
				const float T = I/24.f;
				const float Phase = T*2.36f + Open*.76f;
				const FVector Radial = Side*(Sign*FMath::Sin(Phase)) - Up*FMath::Cos(Phase);
				const FVector Tip = Center+Radial*Radius+Side*(Sign*Open*Radius*.22f);
				const float Width = Radius*(.19f-.19f*T*T);
				const float A = (1.f-T*T*T)*Alpha;
				Body.Point(Tip-Radial*(Width*2.2),Ash,0);
				Body.Point(Tip-Radial*Width,Ash,A*.84f);
				Body.Point(Tip,Silver,A*.74f);
				Light.Point(Tip-Radial*Width,Silver,0);
				Light.Point(Tip,Pearl,A);
				Light.Point(Tip+Radial*3,Silver,0);
				if (I) { Body.Bridge(3); Light.Bridge(3); }
			}
		}
	}
}

void UGhostRivalVisualComponent::Scatter(FVector At,FVector Direction,float Size,bool bMagic)
{
	if (!Surface || !GhostFeedback::Contact()) return;
	if (Sparks.Num()>=8) Sparks.RemoveAt(0,1,EAllowShrinking::No);
	Sparks.Add({At,Direction.GetSafeNormal(UE_SMALL_NUMBER,Rival->GetActorForwardVector()),0.f,Size,
		int32(StrokeID*61u+Sparks.Num()*97u),bMagic});
}

void UGhostRivalVisualComponent::SampleBlade(float Delta)
{
	for (auto& Edge : Trail) Edge.Age += Delta;
	Trail.RemoveAll([](const auto& Edge){ return Edge.Age >= .17f; });
	for (auto& Burst : Sparks) Burst.Age += Delta;
	Sparks.RemoveAll([](const auto& Burst){ return Burst.Age >= .42f; });
	const auto& Combat = *Rival->Combat;
	const auto& Set = *Combat.MoveSet;
	const auto* Move = Set.Find(Combat.CurrentMove());
	int32 Index = INDEX_NONE;
	// The pursuit reuses the attack ID and holds its last sampled frame.
	// Fade the old arc, but don't trace the running pose as a new strike.
	if (Move && !Combat.IsChasingMiss() && bDrawn && !bHidden && GhostFeedback::Trails())
	{
		const float Key = Combat.GetFrame();
		for (int32 I=0; I<Move->Hits.Num(); ++I)
		{
			const auto& H = Move->Hits[I];
			if ((H.Shape==EGhostHitShape::Blade || H.IsSwordWave()) && Key>=H.Start-3 && Key<=H.End+2) Index = I;
		}
	}
	if (Index!=LastWindow)
	{
		LastWindow = Index;
		++StrokeID;
	}
	if (Index==INDEX_NONE) return;
	const auto& Grip = Sword->GetComponentTransform();
	const FVector Root = Grip.TransformPosition(Set.BladeBase);
	const FVector Tip = Grip.TransformPosition(Set.BladeTip);
	if (Trail.Num() && Trail.Last().Stroke==StrokeID)
	{
		const auto Last = Trail.Last();
		if (Tip.Equals(Last.Tip,.3)) return;
		if (FVector::DistSquared(Last.Root,Root)>FMath::Square(145.)) ++StrokeID;
		else
		{
			const FQuat Rotation = FQuat::FindBetweenVectors(Last.Tip-Last.Root,Tip-Root);
			const int32 N = FMath::Clamp(FMath::CeilToInt(Rotation.GetAngle()/.145),1,22);
			for (int32 I=1; I<N; ++I)
			{
				const float T = float(I)/N;
				const FVector Mid = FMath::Lerp(Last.Root,Root,T);
				const FVector V = FQuat::Slerp(FQuat::Identity,Rotation,T).RotateVector(Last.Tip-Last.Root);
				Trail.Add({Mid,Mid+V,Last.Age*(1.f-T),StrokeID});
			}
		}
	}
	Trail.Add({Root,Tip,0.f,StrokeID});
	if (Trail.Num()>96) Trail.RemoveAt(0,Trail.Num()-96,EAllowShrinking::No);
}

void UGhostRivalVisualComponent::DrawArc()
{
	using namespace GhostRivalArc;
	FBatch Body, Light;
	const auto* PC = GetWorld()->GetFirstPlayerController();
	const auto& Set = *Rival->Combat->MoveSet;
	const FVector Forward = Rival->GetActorForwardVector();
	const FVector Side = Rival->GetActorRightVector();
	FVector Eye = Rival->GetActorLocation()+Forward*250.;
	FRotator View = (-Forward).Rotation();
	if (PC) PC->GetPlayerViewPoint(Eye,View);
	const FVector Right = View.Quaternion().GetRightVector(), Up = View.Quaternion().GetUpVector();
	const float Density = FMath::Clamp(GhostFeedback::ParticleScale(),0.f,2.f);
	const auto* Move = Set.Find(Rival->Combat->CurrentMove());
	const bool bThreatTail = Move && (Move->ID == TEXT("Rival.TailBlue") || Move->ID == TEXT("Rival.TailRed"));
	if (!bHidden && (bDrawn || bThreatTail))
	{
		const auto& SwordPose = Sword->GetComponentTransform();
		const FVector Root = SwordPose.TransformPosition(Set.BladeBase);
		const FVector Tip = SwordPose.TransformPosition(Set.BladeTip);
		const bool bGuard = Guard && Guard->IsGuarding();
		if (bGuard)
		{
			const float T = float(GetWorld()->GetTimeSeconds());
			const FVector At = Rival->GetActorLocation()+Forward*45+FVector::UpVector*38.;
			Crescent(Body,Light,At,Side,FVector::UpVector,45.f+.85f*FMath::Cos(T*9),.56f,0.f);
		}
		if (GhostFeedback::Attached())
		{
			const float A = bGuard || IsDrawing() || LastWindow>=0 ? .69f : .105f;
			if (bDrawn) Line(Light,Root,Tip,View.Vector(),1.45f,Silver,A);
			if (bGuard || IsDrawing()) Light.Star(Tip,Up*10,Right*6,Pearl,.82f);
			// Follow the sword mesh through the handoff from sheath to hand.
			// The independent threat glyph and landing ring remain visible with trails off.
			float Progress = 0.f;
			if (bThreatTail && FGhostThreat::Warning(*Move,Rival->Combat->GetFrame(),Progress) != INDEX_NONE)
			{
				const bool bBlue = Move->Hits[0].Threat == EGhostThreatType::Blue;
				const FLinearColor Color = bBlue ? FLinearColor(.012f,.26f,1.f) : FLinearColor(1.f,.007f,.023f);
				const float Draw = Move->DrawFrame / float(Move->Hits[0].Start);
				const float Phase = bDrawn ? FMath::SmoothStep(Draw,1.f,Progress)
					: 1.f-FMath::SmoothStep(0.f,Draw,Progress);
				const FVector At = FMath::Lerp(Root,Tip,Phase);
				const float Flash = 1.f-FMath::SmoothStep(0.f,.10f,FMath::Abs(Progress-.94f));
				Line(Light,Root,Tip,View.Vector(),6.f,Color,.18f+.3f*Progress);
				Line(Light,bDrawn ? Root : Tip,At,View.Vector(),3.f,Color,.82f);
				Light.Halo(At,Right*27.,Up*27.,Color,.57f+.33f*Flash);
				Light.Star(At,Right*(14.+36.*Flash),Up*3.,Pearl,.55f+.45f*Flash);
				Light.Star(At,Up*24.,Right*3.,Pearl,Flash);
			}
			// The closing glint travels down the actual edge. Do not tint a
			// red or blue defense cue, or reveal a feint as a final attack.
			if (Move && !Move->Hits.IsEmpty())
			{
				const auto& Tail = Move->Hits.Last();
				const float Lead = Tail.Start - Rival->Combat->GetFrame();
				if (Tail.IsDecisive() && Tail.Threat == EGhostThreatType::Normal && Lead>=0.f && Lead<14.f)
				{
					const float Phase = 1.f-Lead/14.f;
					const FLinearColor Gold(1.f,.67f,.22f);
					const FVector At = FMath::Lerp(Root,Tip,Phase);
					const float Flash = FMath::Sin(PI*Phase);
					Line(Light,Root,At,View.Vector(),3.f,Gold,Flash);
					Light.Star(At,Right*39.,Up*2.,Gold,Flash);
					Light.Star(At,Up*18.,Right*3.,Pearl,Flash);
				}
			}
		}
	}
	for (int32 I=0; I<Trail.Num(); ++I)
	{
		const auto& Edge = Trail[I];
		const bool bContinue = I && Edge.Stroke==Trail[I-1].Stroke;
		const float T = Edge.Age/.17f;
		const float Weight = 1.f-FMath::SmoothStep(.04f,1.f,T);
		const FVector Along = Edge.Tip-Edge.Root;
		const FVector Front = Edge.Tip+Along*(.025*FMath::Sin(26*T));
		const double W = .17+.21*Weight;
		Body.Point(Front-Along*(W*2.4),Ash,0);
		Body.Point(Front-Along*W,Ash,.81f*Weight);
		Body.Point(Front-Along*.03,Ash,.88f*Weight);
		Body.Point(Front,Silver,.71f*Weight);
		Light.Point(Front-Along*.21,Silver,0);
		Light.Point(Front-Along*.054,Silver,.16f*Weight);
		Light.Point(Front,Pearl,.68f*Weight);
		Light.Point(Front+Along*.024,Pearl,0);
		Light.Point(Front+Along*.057,Silver,.17f*Weight);
		Light.Point(Front+Along*.078,Silver,0);
		if (bContinue) { Body.Bridge(4); Light.Bridge(6); }
	}
	for (const auto& Burst : Sparks)
	{
		const float T = Burst.Age/.42f;
		const float A = FMath::Square(1.f-T);
		const float Radius = Burst.Scale*(45.f+T*128.f);
		const auto& At = Burst.Center;
		const auto& Tint = Burst.bMagic ? FLinearColor(.63f,.27f,1.f) : Silver;
		const FVector Axis = (Right+Up*.38).GetSafeNormal();
		Light.Star(At,Axis*Radius,(Up-Right*.38)*(Radius*.21f),Pearl,A);
		Light.Halo(At,Right*Radius,Up*Radius,Tint,A*.31f);
		if (Burst.Scale>1.5f) Crescent(Body,Light,At,Right,Up,Radius*.57f,A,T);
		FRandomStream Random(Burst.Seed);
		const int32 N = FMath::FloorToInt(Density*Burst.Scale*36.f);
		for (int32 I=0; I<N; ++I)
		{
			const FVector Travel = Random.VRand()+Burst.Direction*.28+FVector::UpVector*.28;
			const FVector P = At+Travel*(Radius*Random.FRandRange(.46f,1.9f)*(1.f-A))
				-FVector::UpVector*(T*T*62.f);
			const float Scale = Random.FRandRange(1.3f,4.2f)*Burst.Scale*A;
			if (I%3)
			{
				Light.Star(P,Travel*Scale*3.7,Up*(Scale*.56f),I%2 ? Pearl : Tint,A);
				continue;
			}
			const FVector Tangent = Travel.Cross(View.Vector()).GetSafeNormal();
			const int32 J = Body.V.Num();
			Body.Point(P+Travel*Scale*3,Silver,A);
			Body.Point(P-Travel*Scale+Tangent*Scale,Ash,A);
			Body.Point(P-Tangent*Scale,I%2 ? Tint : Ash,A);
			Body.Indices.Append({J,J+1,J+2});
		}
	}
	Body.Apply(Surface,0);
	Light.Apply(Surface,1);
}
