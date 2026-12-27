#include "Combat/GhostCombatProjectile.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "GhostSurfaceBatch.h"

void AGhostCombatProjectile::Draw() const
{
	auto* PC = GetWorld()->GetFirstPlayerController();
	if (!PC || !Surface) return;
	FVector Eye;
	FRotator Rotation;
	PC->GetPlayerViewPoint(Eye,Rotation);
	const FVector Right = Rotation.RotateVector(FVector::RightVector);
	const FVector Up = Rotation.RotateVector(FVector::UpVector);
	const FVector Normal = Rotation.Vector();
	const FLinearColor Color = bPlayer ? FLinearColor(.42f,.045f,1.f) : FLinearColor(1.f,.12f,.008f);
	const FLinearColor White = FMath::Lerp(Color,FLinearColor::White,.77f);
	GhostSlash::FBatch FX;
	const float T = FMath::Clamp(Age / FMath::Max(.01f,Duration),0.f,1.f);
	const float Density = GhostFeedback::ParticleScale();
	auto Line = [&](FVector A, FVector B, float Width, FLinearColor Tint, float Alpha)
	{
		const FVector D = FVector::CrossProduct(B-A,Normal).GetSafeNormal(UE_SMALL_NUMBER,Up)*Width;
		FX.Point(A-D,Tint,Alpha); FX.Point(A+D,Tint,Alpha);
		FX.Point(B-D,Tint,Alpha); FX.Point(B+D,Tint,Alpha);
		FX.Bridge(2);
	};
	auto Spark = [&](FVector P,float Size)
	{
		FX.Halo(P, Right*Size*3, Up*Size*3, Color,.72f);
		FX.Halo(P, Right*Size, Up*Size, White,1);
		FX.Star(P, Right*Size*3.6, Up*Size*.25, White,.96f);
		FX.Star(P, Up*Size*2.5, Right*Size*.2, White,.87f);
	};
	auto Arc = [&](FVector A,FVector B,int32 Seed)
	{
		FRandomStream Random(Seed + int32(Age*27));
		FVector Prev=A;
		for (int32 J=1; J<=13; ++J)
		{
			const FVector End = FMath::Lerp(A,B,J/13.) + (J==13 ? FVector::ZeroVector : Random.VRand()*32.f);
			Line(Prev,End,8,Color,.21f*(1-T));
			Line(Prev,End,2,White,1-T);
			Prev=End;
		}
	};
	if (State == EState::Flying)
	{
		Spark(Center,bPlayer ? 12 : 19);
		const FVector Tail = Center - Velocity.GetSafeNormal()*FMath::Min(180.,(Center-Origin).Size());
		const FVector D = FVector::CrossProduct(Velocity,Normal).GetSafeNormal(UE_SMALL_NUMBER,Up);
		for (int J=0; J<=8; ++J)
		{
			const float U = J/8.f;
			FVector P = FMath::Lerp(Tail,Center,U);
			FX.Point(P-D*(2+U*10), Color,0);
			FX.Point(P,White,U*.85f);
			FX.Point(P+D*(2+U*10), Color,0);
			if (J) FX.Bridge(3);
		}
	}
	else
	{
		const bool bCast = State == EState::Charging;
		if (bCast)
		{
			Spark(Origin,6+T*16);
			FX.Ring(Origin,Right,Up,11+T*17,4,Color,White,.6f);
		}
		const bool bGravity = State==EState::Field;
		if (Radius > 0 && (!bCast || Hit.Spell == EGhostSpell::Blast || Hit.Spell == EGhostSpell::Gravity))
		{
			FHitResult Floor;
			FVector P = Center-FVector(0,0,100);
			if (GetWorld()->LineTraceSingleByObjectType(Floor,Center,Center-FVector(0,0,900),
				FCollisionObjectQueryParams(ECC_WorldStatic))) P=Floor.ImpactPoint+FVector(0,0,4);
			const float A = bCast ? .36f+.52f*T : 1.f-T*T;
			const float R = Radius*(bCast ? 1.f : bGravity ? 1.f-.6f*T : .42f+.58f*FMath::Sqrt(T));
			const FVector X=FVector::ForwardVector,Y=FVector::RightVector;
			FX.Ring(P,X,Y,R,12,Color,White,A);
			FX.Ring(P,X,Y,.83f*R,4,Color,Color,A);
			FX.Halo(P,X*R,Y*R,Color,A*.4f);
			for (int I=0; I<12; ++I)
			{
				const FVector D=X.RotateAngleAxis(30*I+Age*80,FVector::UpVector);
				Line(P+D*(R*.85f), P+D*(R*.96f), 2.f, White,A);
				Line(P+D*(R*.81f), P+D.RotateAngleAxis(120,FVector::UpVector)*(R*.81f),1.3f,Color,A*.7f);
			}
			for (int J=0; J<FMath::RoundToInt(23*Density); ++J)
			{
				const float Phase = FMath::Frac(Age*2+J*.155f);
				const FVector D = X.RotateAngleAxis(J*137.f+Age*160,FVector::UpVector);
				const FVector At = P+D*R*(bGravity ? 1.f-Phase : .92f) + FVector(0,0,Phase*140);
				FX.Star(At,Up*12,Right*3,Color,A*(1-Phase));
			}
			if (!bCast && !bGravity)
			{
				Spark(Center,55*(1-T));
				Arc(P,P+FVector(0,0,850),19);
				if (Radius>200) Arc(P,P+FVector(120,30,840),31);
				if (Hit.Spell==EGhostSpell::Chain)
					for (const auto& Other : Contacts)
						if (Other.IsValid()) Arc(Center, Other->GetActorLocation(),43);
			}
		}
	}
	FX.Apply(Surface,0);
}
