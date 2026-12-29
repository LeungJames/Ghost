#include "Combat/GhostCombatProjectile.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "GhostWeaponVisuals.h"

namespace GhostWeaponVisuals
{
namespace Arcane
{
const FLinearColor Deep(.013f,.001f,.032f), Violet(.36f,.045f,.94f), White(.79f,.64f,1.f);

static void Stroke(FBatch& Batch, FVector A, FVector B, FVector Side, FLinearColor Tint, float Alpha)
{
	Batch.Point(A-Side,Tint,0);
	Batch.Point(A,Tint,Alpha);
	Batch.Point(A+Side,Tint,0);
	Batch.Point(B-Side*.78,Tint,0);
	Batch.Point(B,Tint,Alpha);
	Batch.Point(B+Side*.78,Tint,0);
	Batch.Bridge(3);
}
}

void FView::Lightning(FVector A, FVector B, float Width, float Alpha, int32 Seed) const
{
	using namespace Arcane;
	if (Alpha < .014f) return;
	const float Distance = float((B-A).Size());
	const int32 Steps = FMath::Clamp(FMath::CeilToInt(Distance/19.f),5,32);
	const float Spread = FMath::Clamp(Distance*.067f,4.f,27.f);
	FRandomStream Noise(Seed);
	FVector Prev = A;
	for (int32 I=1; I<=Steps; ++I)
	{
		const float U = I/float(Steps);
		const FVector P = FMath::Lerp(A,B,U) + Noise.VRand()*(Spread*FMath::Sin(U*UE_PI));
		const FVector Side = ToEye.Cross(P-Prev).GetSafeNormal(UE_SMALL_NUMBER,Up)*Width;
		Stroke(Light,Prev,P,Side*4.7,Violet,Alpha*.17f);
		Stroke(Light,Prev,P,Side,White,Alpha*.87f);
		if (I%6 == 2 && Width>2.f)
		{
			const FVector Branch = (B-A).GetSafeNormal() + Noise.VRand()*1.49;
			FVector From = P;
			for (int32 J=1; J<=5; ++J)
			{
				const FVector Tip = P + Branch*(J*12)+Noise.VRand()*9;
				Stroke(Light,From,Tip,ToEye.Cross(Tip-From).GetSafeNormal()*1.68,White,Alpha*(.7f-.1f*J));
				From = Tip;
			}
		}
		Prev = P;
	}
}

void FView::Runes(FVector Center, FVector Axis, float Radius, float Time, float Alpha, int32 Segments) const
{
	using namespace Arcane;
	if (Alpha < .012f) return;
	FVector X,Y;
	Axis.FindBestAxisVectors(X,Y);
	const float W = FMath::Clamp(Radius*.016f,.93f,4.2f);
	for (int32 I=0; I<Segments; ++I)
	{
		const float Angle = UE_TWO_PI*I/Segments + Time*(I%3 ? 1.26f : -.74f);
		const FVector D = X*FMath::Cos(Angle)+Y*FMath::Sin(Angle);
		const FVector Tangent = Axis.Cross(D);
		const FVector At = Center+D*Radius*(I%3 ? 1.f : .73f);
		const float A = Alpha*(.56f+.43f*FMath::Sin(Time*7+I*11));
		const FVector S = Tangent*(Radius*1.76/Segments);
		const FVector Stem = D*(Radius*.085);
		Stroke(Light,At-S,At+S,D*W,Violet,A);
		Stroke(Light,At-Stem,At+Stem,Tangent*W,White,A*.68f);
		Stroke(Light,At+Stem,At+S*.64,D*W,Violet,A);
		if (I%2) Stroke(Light,At-Stem,At-S*.62,D*W,Violet,A*.78f);
	}
}

void FView::Cloud(FVector Floor, float Size, float Time, float Strength, bool bCharging) const
{
	using namespace Arcane;
	const FVector Z = FVector::UpVector, X = FVector::ForwardVector;
	const FVector Sky = Floor+Z*378;
	const float Turn = Time*(bCharging ? 1.f : 1.43f);
	const float R = 462.f*Size;
	// A moving, broken sheet of light under the currents carries the reflection between glyphs.
	for (int32 I=0; I<8; ++I)
	{
		const FVector D = X.RotateAngleAxis(I*47.f-Turn*47,Z);
		const FVector Side = Z.Cross(D);
		const FVector At = Floor + D*(R*(.49f+.13f*FMath::Sin(I+Turn*7)));
		const float A = Strength*(.64f+.32f*FMath::Sin(3.f*I+Turn*8));
		Ink.Halo(At,D*(R*.61f),Side*(R*.98f),Deep,A*.56f);
		Light.Halo(At,D*(R*.57f),Side*R,Violet,A*.134f);
	}
	const int32 CountMist = 24+Count(32);
	for (int32 I=0; I<CountMist; ++I)
	{
		const float Q = FMath::Frac(I*.618f+Turn*.46f);
		const FVector D = X.RotateAngleAxis(I*137.f-Turn*132,Z);
		const FVector At = Sky + D*(R*(1.f-Q)) + Z*(37*FMath::Sin(I*531+Turn*7)-42*Q);
		const float A = FMath::Sin(UE_PI*Q)*Strength*(.76f+.21f*FMath::Sin(I*714+Turn*8));
		const float W = (237+72*FMath::Cos(I*315.f))*Size;
		Ink.Star(At,Right*W,Up*(.56*W),I%3 ? Deep : FLinearColor(.087f,.012f,.174f),A*.92f);
		Light.Star(At-Z*24,Right*W,Up*(W*.46),Violet,A*.067f);
	}
	Runes(Sky-Z*47,Z,R*.81f,Turn,Strength*.88f,23);
	Runes(Floor,Z,R*.87f,-Turn,Strength,24);
	for (int32 I=0; I<9; ++I)
	{
		const float Speed = (I%3 ? 1.f : -.67f)*(2.91f+.19f*I);
		for (int32 J=0; J<=37; ++J)
		{
			const float U = J/37.f;
			const float Angle = I*4.11f+U*4.7f+Turn*Speed;
			const FVector D(FMath::Cos(Angle), FMath::Sin(Angle), 0);
			const float Pulse = FMath::Sin(U*UE_PI)*(.48f+.46f*FMath::Sin(U*15.f+I*23.f-Time*12));
			const float A = Strength*Pulse;
			const float H = I<3 ? .017f+.013f*FMath::Sin(U*12) : FMath::Clamp((U*.8f+.13f+.1f*FMath::Sin(I+U*5)),0.f,1.f);
			const FVector P = Floor + Z*(H*361) + D*(R*(.54f+.37f*H+.12f*FMath::Sin(Angle+U*6)));
			const FVector Side = (Z*.69+D*.45)*(13+4*FMath::Sin(Angle+Turn*4));
			Light.Point(P-Side,Violet,0);
			Light.Point(P-Side*.09,Violet,A*.23f);
			Light.Point(P,White,A*.31f);
			Light.Point(P+Side,Violet,0);
			if (J) Light.Bridge(4);
		}
	}
	for (int32 I=0; I<Count(90); ++I)
	{
		const float H = FMath::Frac(I*.6147f+Turn*(.9f+.13f*(I%4)));
		const FVector D = X.RotateAngleAxis(I*137.f+H*126,Z);
		const FVector At = Floor + Z*(H*345)+D*(R*(.25f+.13f*(I%5)));
		const float A = FMath::Sin(UE_PI*H)*Strength;
		if (I%4 == 0) Fragment(At,D.RotateAngleAxis(Turn*310,Z.Cross(D))*11,6,Deep,A,false);
		Light.Star(At,(Z+Z.Cross(D))*12,D*2.5,Violet,A*.59f);
	}
	for (int32 I=0; I<5; ++I)
	{
		const FVector D = X.RotateAngleAxis(I*72.f+Time*41.f,Z);
		const FVector A = Sky + D*(R*.78);
		const int32 Seed = FMath::FloorToInt(13*Time)+117*I;
		Lightning(A,Sky-D.RotateAngleAxis(81,Z)*(R*.36),2.2f,Strength*.67f,Seed);
		if (bCharging && I%2)
			Lightning(A, Floor+D*(R*.42)+Z*(114+73*FMath::Sin(Time*15+I)),1.8f,Strength*.48f,Seed+19);
	}
}
}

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
	const auto Weapon = Hit.Presentation ? Hit.Presentation->Cue.Weapon : EGhostWeaponFeel::Mage;
	const bool bBlade = bPlayer && Weapon == EGhostWeaponFeel::Katana;
	const bool bGlove = bPlayer && Weapon == EGhostWeaponFeel::Fist;
	const FLinearColor Color = !bPlayer ? FLinearColor(1.f,.12f,.008f) : bBlade ? FLinearColor(.04f,.59f,1.f) :
		bGlove ? FLinearColor(1.f,.034f,.008f) : FLinearColor(.42f,.045f,1.f);
	const FLinearColor White = FMath::Lerp(Color,FLinearColor::White,.77f);
	GhostSlash::FBatch FX, Ink, Glass;
	const float T = FMath::Clamp(Age / FMath::Max(.01f,Duration),0.f,1.f);
	const float Density = GhostFeedback::ParticleScale();
	GhostWeaponVisuals::FView View{Ink,FX,Glass,-Normal,Right,Up,Density};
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
	if (bBlade || bGlove)
	{
		// A ranged assist inherits the incoming fighter's weapon language.
		if (State == EState::Charging) Spark(Origin, 4.f + 10.f*T);
		else
		{
			const float Strength = FMath::Square(1.f - T);
			const FVector Travel = (Center-Origin).GetSafeNormal(UE_SMALL_NUMBER,Normal);
			const FVector Span = (Right*.82 + Up*.57).GetSafeNormal();
			Line(Origin,Center,12.f,Color,.26f*Strength);
			if (bBlade)
			{
				for (int32 I=0; I<=32; ++I)
				{
					const float U = I/16.f - 1.f;
					const float Width = 1.f-FMath::Square(U);
					const FVector P = Center + Span*(Radius*U) + Travel*(Width*108.f-78.f+120.f*T);
					FX.Point(P - Travel*(Width*106.f),Color,0.f);
					FX.Point(P - Travel*(Width*32.f),Color,Strength*Width);
					FX.Point(P,White,Strength*Width);
					FX.Point(P+Travel*6.f,Color,0.f);
					if (I) FX.Bridge(4);
				}
			}
			else
			{
				for (int32 I=0; I<11; ++I)
				{
					const FVector D = Right.RotateAngleAxis(137*I+T*110,Normal);
					View.Flame(Center+D*(16+T*67),Travel*115+D*(62*T),28.f,I+T*15,Strength);
				}
			}
			Spark(Center,44.f*Strength);
		}
	}
	else if (State == EState::Flying)
	{
		Spark(Center,bPlayer ? 12 : 19);
		const FVector Tail = Center - Velocity.GetSafeNormal()*FMath::Min(180.,(Center-Origin).Size());
		const FVector D = FVector::CrossProduct(Velocity,Normal).GetSafeNormal(UE_SMALL_NUMBER,Up);
		if (bPlayer && GhostFeedback::Trails())
		{
			const FVector Travel = Velocity.GetSafeNormal();
			View.Runes(Center,Travel,24.f,Age*8,1.f,7);
			for (int I=0; I<3; ++I)
				for (int J=0; J<=17; ++J)
				{
					const float U = J/17.f;
					const FVector R = D.RotateAngleAxis(Age*671+I*120+U*231,Travel);
					const FVector P = FMath::Lerp(Tail,Center,U)+R*(28.f-14.f*U);
					Ink.Point(P-R*11,Color,0);
					Ink.Point(P,FLinearColor(.015f,.001f,.033f),U*.94f);
					Ink.Point(P+R*5,Color,0);
					FX.Point(P-R*4,Color,0);
					FX.Point(P,Color,U*.47f);
					FX.Point(P+R*4,Color,0);
					if (J) { Ink.Bridge(3); FX.Bridge(3); }
				}
		}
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
	else if (bPlayer)
	{
		const FVector Z = FVector::UpVector;
		if (State == EState::Charging && GhostFeedback::Trails())
		{
			Spark(Origin,4+T*11);
			View.Runes(Origin,-Normal,11+T*21,Age*3,T,8);
			const bool bStorm = ID == TEXT("Mage.Storm");
			const bool bCharge = ID == TEXT("Mage.Charge");
			if ((bStorm || bCharge || Hit.Spell == EGhostSpell::Gravity) && GhostFeedback::Ground())
			{
				FHitResult Floor;
				if (GetWorld()->LineTraceSingleByObjectType(Floor,Center,Center-Z*980,FCollisionObjectQueryParams(ECC_WorldStatic)))
				{
					const FVector P = Floor.ImpactPoint+Floor.ImpactNormal*3;
					if (bStorm || bCharge)
					{
						const float Q = bCharge ? .57f*T : .57f+.43f*T;
						View.Cloud(P,.54f+.46f*Q,Q-1.f,Q,true);
					}
					else
					{
						View.Runes(P,Floor.ImpactNormal,Radius*(.37f+.21f*T),Age,T,12);
						for (int32 I=0; I<View.Count(41); ++I)
						{
							const FVector D = FVector::ForwardVector.RotateAngleAxis(137*I+T*T*47,Z);
							const FVector Rock = P+D*(Radius*(.38f+.09f*(I%6))*(1.f-.41f*T*T))+Z*(T*(53+I%9*9));
							View.Fragment(Rock,D.RotateAngleAxis(T*113,Z)*8,4,FLinearColor(.074f,.016f,.17f),T,false);
						}
					}
				}
			}
		}
		else if (State == EState::Flash && GhostFeedback::Contact())
		{
			const int32 Phase = FMath::FloorToInt(Age*19)+Window*193;
			const float A = 1.f-T;
			if (Hit.Spell == EGhostSpell::Chain)
			{
				FVector From = Origin;
				for (int I=0; I<ChainHits.Num(); ++I)
				{
					auto* Other = ChainHits[I].Get();
					if (!Other || Age < I*.022f) break;
					const FVector To = Other->GetActorLocation();
					View.Lightning(From,To,4.6f,A,Phase+I);
					From = To;
				}
			}
			else if (Hit.Spell == EGhostSpell::Nova)
			{
				const bool bLand = ID == TEXT("Mage.Land");
				const FVector P = bLand ? Center-Z*(GetOwner()->GetSimpleCollisionHalfHeight()-6) : Center;
				for (int32 I=0; I<11; ++I)
				{
					const FVector D = FVector::ForwardVector.RotateAngleAxis(I*137.f,Z);
					const FVector End = P + D*(Radius*(.47f+.51f*T)) + Z*(bLand ? 19 : I%5*32-64);
					View.Lightning(P,End,3.7f,A,Phase+I);
				}
			}
			else if (Hit.Spell == EGhostSpell::Bolt)
			{
				View.Runes(Center,-Normal,Radius*A,Age*3,A,9);
				Spark(Center,17*A);
			}
			else if (IsStormAssist() && GhostFeedback::SpatialImpacts())
			{
				const float Pulse = 1.f - FMath::SmoothStep(.09f,.71f,T);
				const bool bFloor = !SigilNormal.IsNearlyZero() && GhostFeedback::Ground();
				if (Pulse > 0.f)
					View.Lightning(Center+Z*540,bFloor ? SigilCenter : Center,6.5f,Pulse,Phase);
				if (bFloor)
				{
					const float Rim = Radius*(.32f+.68f*(1.f-A*A*A));
					View.Runes(SigilCenter,SigilNormal,Rim,Age*3,A*A,12);
				}
			}
			else if (ID != TEXT("Mage.Storm") && ID != TEXT("Mage.Thunder"))
			{
				const bool bLift = ID == TEXT("Mage.Lift");
				const FVector Top = Center + Z*(bLift ? 278*T : 415);
				View.Lightning(bLift ? Center : Top,bLift ? Top : Center,4.1f,A,Phase);
				View.Runes(Center,Z,117*A,Age*3,A,8);
			}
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
			}
		}
	}
	FX.Apply(Surface,0);
	Ink.Apply(Surface,1);
}
