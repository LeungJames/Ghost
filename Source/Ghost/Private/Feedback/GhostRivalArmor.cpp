#include "GhostRivalArmor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"

namespace GhostRivalArmor
{
// Hard creases are intentional. Thin plates have a reverse side, so a raised
// arm never exposes a missing face or a black normal on the inside of the cuff.
struct FPanel
{
	TArray<FVector> Points, Normals;
	TArray<int32> Indices;

	void Face(FVector A, FVector B, FVector C)
	{
		const FVector Normal = (C-A).Cross(B-A).GetSafeNormal();
		if (Normal.IsZero()) return;
		const int32 Start = Points.Num();
		Points.Append({A,B,C,C,B,A});
		Normals.Append({Normal,Normal,Normal,-Normal,-Normal,-Normal});
		for (int32 I=0; I<6; ++I) Indices.Add(Start+I);
	}

	void Plate(FVector A, FVector B, FVector C, FVector D)
	{
		Face(A,B,C);
		Face(C,D,A);
	}

	void Hoop(FVector Center, FVector U, FVector V, float Width, FVector Depth,
		float Start = 0.f, float End = 360.f)
	{
		auto Section = [&](int32 I)
		{
			const float Phase = FMath::DegreesToRadians(FMath::Lerp(Start,End,I/32.f));
			return Center + U*FMath::Cos(Phase) + V*FMath::Sin(Phase);
		};
		for (int32 I=1; I<=32; ++I)
		{
			const FVector A = Section(I-1), B = Section(I);
			Plate(A,B,B+Depth,A+Depth);
			Plate(A+Depth,B+Depth,FMath::Lerp(B,Center,Width)+Depth,FMath::Lerp(A,Center,Width)+Depth);
		}
	}
};

struct FSuit
{
	const TArray<TObjectPtr<UMaterialInterface>>& Finishes;
	FPanel Piece[Count];

	explicit FSuit(const TArray<TObjectPtr<UMaterialInterface>>& Palette) : Finishes(Palette) {}

	void Attach(USceneComponent& Parent, FName Bone, FQuat Rotation = FQuat::Identity)
	{
		auto* Armor = NewObject<UProceduralMeshComponent>(Parent.GetOwner(),NAME_None,RF_Transient);
		Armor->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Armor->SetGenerateOverlapEvents(false);
		Armor->SetCanEverAffectNavigation(false);
		Armor->SetupAttachment(&Parent,Bone);
		Armor->SetRelativeRotation(Rotation);
		for (int32 I=0; I<Count; ++I)
		{
			auto& Part = Piece[I];
			if (Part.Points.IsEmpty()) continue;
			Armor->SetMaterial(I,Finishes[I]);
			Armor->CreateMeshSection(I,Part.Points,Part.Indices,Part.Normals,{},{},{},false);
			Part = {};
		}
		Armor->RegisterComponent();
	}

	// Translate authored forward/right/up into the rig's rest frame once.
	// All subsequent posing is a regular bone attachment.
	void Mount(USkeletalMeshComponent& Body,FName Bone)
	{
		const auto& Ref = Body.GetSkeletalMeshAsset()->GetRefSkeleton();
		const auto& Rest = Ref.GetRefBonePose();
		FQuat Axis = FQuat::Identity;
		for (int32 I=Ref.FindBoneIndex(Bone); I!=INDEX_NONE; I=Ref.GetParentIndex(I))
			Axis = Rest[I].GetRotation()*Axis;
		Attach(Body,Bone,(Body.GetRelativeRotation().Quaternion()*Axis).Inverse());
	}

	void Visor()
	{
		auto& White = Piece[Pearl];
		auto& Black = Piece[Lacquer];
		for (int32 S : {-1,1})
		{
			const FVector Brow(16.3,0,9.6), Ridge(11.5,0,17.4), Temple(7.,10.6*S,14.4);
			const FVector Outer(10.3,10.9*S,10.), Inner(15.,2.1*S,8.);
			const FVector Jaw(8.,8.*S,-.4), Chin(12.4,0,-4.8), Nose(17.,0,4.4);
			White.Face(Ridge,Brow,Temple);
			White.Plate(Temple,Brow,Inner,Outer);
			White.Face(Nose,Inner,Brow);
			White.Face(Nose,Chin,Jaw);
			White.Plate(Nose,Jaw,Outer-FVector(0,0,1.8),Inner-FVector(0,0,1.6));
			Black.Plate(Inner,Outer,Outer-FVector(0,0,1.8),Inner-FVector(0,0,1.6));
			Piece[Steel].Face(FVector(14.95,3.*S,7.25),FVector(11.9,9.4*S,8.78),FVector(13.9,6.*S,7.24));
			Black.Face(Chin+FVector(.1,0,0),FVector(13.1,4.*S,.6),FVector(12.9,5.1*S,2.));
			// Oblique swept-back cheek fins and charcoal temples beneath the porcelain.
			const FVector Ear(-7.,11.5*S,9.);
			Black.Plate(Temple,Outer,Jaw,Ear);
			Piece[Iron].Plate(Outer,Ear,FVector(-9,12.*S,2.2),Jaw);
			Piece[Steel].Face(Outer,FVector(-10,12.5*S,13.),FVector(4.,12.*S,7.9));
			White.Face(Outer,FVector(-9.,12.5*S,1.1),FVector(6,11.4*S,5.2));
			Piece[Iron].Plate(Temple,Ridge,FVector(-7.,0.,17.),Ear);
		}
		// Open moon crest. Leave clear negative space between the two tapered horns.
		for (int32 I=1; I<=36; ++I)
		{
			auto Arc = [](int32 Step,bool bInside)
			{
				const double T = Step/36.;
				const double A = (T-.5)*4.84;
				const double R = 13.5 - (bInside ? 3.5*FMath::Sin(T*UE_PI) : 0.);
				return FVector(13.7+4.1*FMath::Cos(A),R*FMath::Sin(A),23.4-R*FMath::Cos(A));
			};
			const FVector A = Arc(I-1,false), B = Arc(I,false);
			const FVector C = Arc(I,true), D = Arc(I-1,true);
			const FVector Back(-1.45,0,0);
			Piece[Steel].Plate(A,B,C,D);
			Piece[Iron].Plate(A+Back,B+Back,C+Back,D+Back);
			White.Plate(A,B,B+Back,A+Back);
			Piece[Iron].Plate(D,C,C+Back,D+Back);
		}
	}

	void Shoulder(double Side)
	{
		for (int32 Tier=0; Tier<3; ++Tier)
		{
			// Offset lames overlap like roof tiles. Set the higher ridge on the scabbard arm.
			const double Lift = Side < 0 ? 3. : 0.;
			auto At = [&](int32 Sample,double T)
			{
				const double A = (Sample/14.-.5)*3.62;
				const double R = 12.-Tier*.85+T*(2.8+Lift*.36);
				return FVector(R*FMath::Sin(A), Side*(R*FMath::Cos(A)-1.8),
					9.+Lift-6.4*Tier - T*7.8 + (1.-Tier*.4)*2.*FMath::Cos(A*2));
			};
			for (int32 J=1; J<=14; ++J)
			{
				auto Band = [&](double A,double B,EFinish Material)
				{
					Piece[Material].Plate(At(J-1,A),At(J,A),At(J,B),At(J-1,B));
				};
				Band(0.,.77,Tier ? Lacquer : Iron);
				Band(.77,.88,Tier ? Iron : Steel);
				Band(.88,1.,Tier ? Steel : Pearl);
				if (!Tier) Piece[Iron].Face(At(J-1,0),At(J,0),FVector(-4,-6*Side,10.+Lift));
			}
		}
	}

	void Girdle()
	{
		auto& Belt = Piece[Iron];
		const FVector U(15.8,0,0), V(0,18.2,0);
		Belt.Hoop(FVector(0,0,3.),U,V,.17f,FVector(0,0,8.));
		for (double Z : {3.,6.,9.8})
			Piece[Steel].Hoop(FVector(0,0,Z),U*1.037,V*1.037,.036f,FVector(0,0,.72));
		for (int32 S : {-1,1})
		{
			for (int32 Tile=0; Tile<3; ++Tile)
			{
				auto P = [&](double I,double T)
				{
					const double A = (Tile+I)*.7+.45;
					const double L = 16.+(Tile==1 ? 7. : 0.);
					return FVector(FMath::Cos(A)*(16.+T*6.),
						S*FMath::Sin(A)*(19.+T*7.),3.2-T*(L-3.*FMath::Abs(I-.5)));
				};
				for (int32 I=1; I<=4; ++I)
				{
					const double A = .04+.23*(I-1), B = A+.23;
					Piece[Lacquer].Plate(P(A,0),P(B,0),P(B,.91),P(A,.91));
					Piece[Steel].Plate(P(A,.91),P(B,.91),P(B,1.),P(A,1.));
				}
			}
		}
		Piece[Pearl].Hoop(FVector(16,0,7),FVector(0,4.8,0),FVector(0,0,4.8),.34f,FVector(1.5,0,0),120,410);
	}

	void Fittings(UStaticMeshComponent& Sword, UStaticMeshComponent& Sheath)
	{
		const FVector U(1,0,0), V(0,1,0), Z(0,0,1);
		for (double D : {-9.,-6.,2.,5.})
		{
			const FVector P = Z*D-U*.79;
			Piece[D==-9. || D==5. ? Pearl : Steel].Hoop(P,U*3.7,V*1.95,.2f,Z*1.14);
		}
		Attach(Sheath,NAME_None);
		Piece[Pearl].Hoop(Z*9.2,U*5.5,V*5.5,.25f,Z*1.1,38,324);
		for (int32 I=0; I<9; ++I)
			Piece[Steel].Hoop(Z*(6.-3.6*I),U*1.87,V*1.37,.14f,Z*.54);
		Attach(Sword,NAME_None);
	}
};

void Fit(USkeletalMeshComponent& Body, UStaticMeshComponent& Sword, UStaticMeshComponent& Sheath,
	const TArray<TObjectPtr<UMaterialInterface>>& Finishes)
{
	if (!Body.GetSkeletalMeshAsset() || Finishes.Num()!=Count) return;
	FSuit Suit(Finishes);
	Suit.Visor();
	Suit.Mount(Body,TEXT("head"));
	Suit.Girdle();
	Suit.Mount(Body,TEXT("pelvis"));
	for (double Side : {-1.,1.})
	{
		Suit.Shoulder(Side);
		Suit.Mount(Body,Side<0 ? TEXT("upperarm_l") : TEXT("upperarm_r"));
	}
	Suit.Fittings(Sword,Sheath);
	static const FName Tint(TEXT("Paint Tint"));
	for (int32 Section=0; Section<Body.GetNumMaterials(); ++Section)
	{
		auto* Mat = Body.GetMaterial(Section);
		FLinearColor Existing;
		if (!Mat || !Mat->GetVectorParameterValue(Tint,Existing)) continue;
		const bool bTorso = Mat->GetName().Contains(TEXT("_02"));
		if (auto* Coating = Body.CreateDynamicMaterialInstance(Section,Mat))
			Coating->SetVectorParameterValue(Tint,bTorso ? FLinearColor(.011f,.014f,.023f) : FLinearColor(.046f,.054f,.069f));
	}
}
}
