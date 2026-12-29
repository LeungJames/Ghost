#include "Feedback/GhostHitFlashComponent.h"

#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostPoiseComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "Feedback/GhostWeaponFXComponent.h"
#include "GameFramework/Character.h"
#include "GhostSurfaceBatch.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"

// Only the surface stain follows the skeleton. Store each released shard once
// in world coordinates, including when another hit replaces the stain.
struct FGhostWound
{
	// Six independently animated, overlapping cuts in the same overlay draw.
	struct FCut
	{
		FName Bone;
		FVector Offset, Tangent;
		double Start;
		float Length;
	};
	TArray<FCut,TInlineAllocator<6>> Cuts;
	struct FChip
	{
		FVector P, Velocity;
		FLinearColor Color;
		double Born;
		float Life, Size;
		int32 Kind;
	};
	TArray<FChip> Chips;
	FName Bone;
	FVector Offset, Tangent, Normal, Origin, Previous;
	FLinearColor Tint;
	double Start = 0.;
	float Duration = 0.f, Peak = 0.f, Radius = 0.f;
	int32 Kind = 0, Emitted = 0, Seed = 0;
	bool bStrong = false, bExecution = false, bDead = false;
};

UGhostHitFlashComponent::UGhostHitFlashComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

void UGhostHitFlashComponent::BeginPlay()
{
	Super::BeginPlay();
	if (auto* Combat = GetOwner()->FindComponentByClass<UGhostCombatComponent>())
		Combat->OnCombatReset.AddUniqueDynamic(this,&UGhostHitFlashComponent::Restore);
	if (GetOwner()->GetNetMode() == NM_DedicatedServer || !FApp::CanEverRender()) return;
	auto* Base = GhostFeedback::Material(TEXT("M_GhostWound"));
	if (Base) Overlay = UMaterialInstanceDynamic::Create(Base,this);
	Ink = GhostFeedback::Material(TEXT("M_KatanaSlash"));
	Glow = GhostFeedback::Material(TEXT("M_ImpactGlow"));
	Prism = GhostFeedback::Glass();
}

void UGhostHitFlashComponent::Flash(const FGhostResolvedHit& Hit, float Opacity)
{
	auto* Fighter = Cast<ACharacter>(GetOwner());
	if (!Fighter || !Overlay) return;
	// A dispersed enemy already emitted its finishing effect. Do not add a second
	// red spray or schedule blood decals against the now invisible body.
	if (Hit.bKilled && Fighter->IsHidden()) return Restore();
	auto* Mesh = Fighter->GetMesh();
	const auto& C = Hit.Contact;
	if (!Mesh || C.Victim != Fighter || C.ImpactPoint.ContainsNaN()) return;
	FName Bone = C.HitBone;
	if (Mesh->GetBoneIndex(Bone) == INDEX_NONE) Bone = Mesh->FindClosestBone(C.ImpactPoint);
	if (Bone.IsNone()) return;
	const FTransform Anchor = Mesh->GetSocketTransform(Bone);
	const FVector Delta = C.ImpactPoint-Anchor.GetLocation();
	if (!Hit.bArmored || Hit.bBrokePoise || Hit.bKilled)
	{
		if (auto* Effects = Fighter->FindComponentByClass<UGhostWeaponFXComponent>())
			Effects->BloodSpray(Hit,Anchor.GetLocation()+Delta.GetClampedToMaxSize(14.));
	}
	if (!GhostFeedback::Attached() || Opacity <= 0.f) return;
	// Ground contacts may be well outside the victim. Leave those to world FX.
	if (Delta.SizeSquared() > FMath::Square(68.)) return;
	const FVector Push = C.AttackDirection.GetSafeNormal(UE_SMALL_NUMBER,Fighter->GetActorForwardVector());
	const FVector Normal = C.ImpactNormal.GetSafeNormal(UE_SMALL_NUMBER,-Push);
	FVector Along = FVector::VectorPlaneProject(C.SlashDirection,Normal);
	if (!Along.Normalize())
	{
		FVector Across;
		Normal.FindBestAxisVectors(Along,Across);
	}
	if (!Wound) Wound = MakeShared<FGhostWound>();
	auto& W = *Wound;
	W.Bone = Bone;
	W.Offset = Anchor.InverseTransformVector(Delta.GetClampedToMaxSize(14.));
	W.Tangent = Anchor.InverseTransformVectorNoScale(Along);
	W.Normal = Anchor.InverseTransformVectorNoScale(Normal);
	W.Origin = W.Previous = Anchor.TransformPosition(W.Offset);
	W.bExecution = Hit.bKilled && C.MoveID.ToString().StartsWith(TEXT("Execute."));
	W.bDead = Hit.bKilled;
	W.bStrong = !Hit.bArmored && (Hit.Cue.bHeavy || Hit.Cue.bSlam || Hit.Cue.bCharged ||
		Hit.bBrokePoise || Hit.bKilled || C.MoveID == TEXT("Orbit.Burst"));
	W.Kind = INDEX_NONE;
	W.Tint = Hit.Cue.Tint;
	switch (Hit.Cue.Weapon)
	{
	case EGhostWeaponFeel::Katana: W.Kind = 0; W.Tint = {.24f,.73f,1}; break;
	case EGhostWeaponFeel::Fist: W.Kind = 1; W.Tint = {1,.125f,.008f}; break;
	case EGhostWeaponFeel::Briar: W.Kind = 2; W.Tint = {.055f,1.f,.29f}; break;
	case EGhostWeaponFeel::Mage: W.Kind = 2; W.Tint = {.49f,.085f,1}; break;
	case EGhostWeaponFeel::Orbit: W.Kind = 3; W.Tint = {.65f,.29f,1}; break;
	default: break;
	}
	W.Start = GetWorld()->GetAudioTimeSeconds();
	W.Peak = Opacity * (Hit.bArmored ? .48f : Hit.Cue.bRapid ? .65f : 1.f);
	W.Duration = W.Kind < 0 ? .11f : W.bStrong ? (W.Kind==1 ? 1.04f : .82f) : .31f;
	W.Radius = W.bStrong ? 61.f : 23.f;
	W.Emitted = 0;
	W.Seed = int32(Hit.AttackSerial*397u + C.HitIndex);
	if (!Hit.bArmored || Hit.bBrokePoise || Hit.bKilled)
	{
		if (W.Cuts.Num() == 6) W.Cuts.RemoveAt(0);
		const float Size = W.bDead ? 42.f : Hit.bBrokePoise ? 34.f : W.bStrong ? 28.f : Hit.Cue.bRapid ? 14.f : 20.f;
		const FVector ScarTangent = W.Tangent.RotateAngleAxis(float(W.Seed % 37)-18.f,W.Normal);
		W.Cuts.Add({Bone,W.Offset,ScarTangent,GetWorld()->GetTimeSeconds(),Size});
	}
	auto Cover = [this](UMeshComponent* Part)
	{
		if (!Part || Part->GetOverlayMaterial() == Overlay) return;
		Saved.Add(Part,Part->GetOverlayMaterial());
		Part->SetOverlayMaterial(Overlay);
	};
	Cover(Mesh);
	if (Fighter->FindComponentByClass<UGhostPoiseComponent>())
	{
		TInlineComponentArray<UStaticMeshComponent*> Parts(Fighter);
		for (auto* Part : Parts)
		{
			const FName Socket = Part->GetAttachSocketName();
			if (Socket == TEXT("head") || Socket == TEXT("clavicle_l") || Socket == TEXT("clavicle_r")) Cover(Part);
		}
	}
	SetComponentTickEnabled(true);
	Paint(W.Start);
}

void UGhostHitFlashComponent::Paint(double Now)
{
	auto* Fighter = CastChecked<ACharacter>(GetOwner());
	auto* Mesh = Fighter->GetMesh();
	auto& W = *Wound;
	if (!GhostFeedback::Attached() || !Mesh || Fighter->IsHidden() || Mesh->GetBoneIndex(W.Bone)==INDEX_NONE)
	{
		Restore();
		return;
	}
	const FTransform Anchor = Mesh->GetSocketTransform(W.Bone);
	const FVector P = Anchor.TransformPosition(W.Offset);
	const FVector X = Anchor.TransformVectorNoScale(W.Tangent);
	const FVector N = Anchor.TransformVectorNoScale(W.Normal);
	const FVector Y = N.Cross(X), Z = FVector::UpVector;
	const float Age = float(Now-W.Start);
	const float T = FMath::Clamp(Age/W.Duration,0.f,1.f);
	const float Fade = 1.f-FMath::SmoothStep(.35f,1.f,T);
	const float Radius = W.Radius*(.46f+.54f*FMath::SmoothStep(0.f,.28f,T));
	const float Flash = 1.f-FMath::SmoothStep(.0f,.067f,Age);
	Overlay->SetVectorParameterValue(TEXT("Center"),FLinearColor(FVector3f(P)));
	Overlay->SetVectorParameterValue(TEXT("Along"),FLinearColor(FVector3f(X)));
	Overlay->SetVectorParameterValue(TEXT("Across"),FLinearColor(FVector3f(Y)));
	Overlay->SetVectorParameterValue(TEXT("Tint"),W.Tint*(1.f+.85f*Flash));
	Overlay->SetVectorParameterValue(TEXT("Shape"),FLinearColor(Radius,W.Peak*Fade,float(W.Kind)));
	const double Clock = GetWorld()->GetTimeSeconds();
	W.Cuts.RemoveAll([Clock](const auto& Cut){return Clock-Cut.Start >= 40.;});
	static const FName Centers[] = {TEXT("Cut0"),TEXT("Cut1"),TEXT("Cut2"),TEXT("Cut3"),TEXT("Cut4"),TEXT("Cut5")};
	static const FName Edges[] = {TEXT("Edge0"),TEXT("Edge1"),TEXT("Edge2"),TEXT("Edge3"),TEXT("Edge4"),TEXT("Edge5")};
	for (int32 I=0; I<6; ++I)
	{
		FVector Edge = FVector::ZeroVector;
		if (W.Cuts.IsValidIndex(I))
		{
			const auto& Cut = W.Cuts[I];
			const auto Socket = Mesh->GetSocketTransform(Cut.Bone);
			const FVector At = Socket.TransformPosition(Cut.Offset);
			const float Elapsed = float(Clock-Cut.Start);
			const float Spread = (.61f+.39f*FMath::SmoothStep(0.f,.51f,Elapsed))*(1.f-FMath::SmoothStep(31.f,40.f,Elapsed));
			Edge = Socket.TransformVectorNoScale(Cut.Tangent)*(Cut.Length*Spread);
			Overlay->SetVectorParameterValue(Centers[I],FLinearColor(FVector3f(At)));
		}
		Overlay->SetVectorParameterValue(Edges[I],FLinearColor(FVector3f(Edge)));
	}
	const float Density = GhostFeedback::ParticleScale();
	GhostSlash::FBatch Dark, Light, Glass;
	auto Line = [](GhostSlash::FBatch& B, FVector A, FVector End, FVector Axis, FLinearColor Color, float Alpha)
	{
		for (const FVector& V : {A,End})
		{
			B.Point(V-Axis,Color,0);
			B.Point(V,Color,Alpha);
			B.Point(V+Axis,Color,0);
		}
		B.Bridge(3);
	};
	if (W.Kind == 2 && T < .83f)
	{
		const FName Bones[] = {TEXT("upperarm_l"),TEXT("spine_04"),TEXT("upperarm_r"),TEXT("pelvis")};
		FRandomStream R(W.Seed+FMath::FloorToInt(Age*26));
		for (int32 I = 0; I < (W.bStrong ? 4 : 2); ++I)
		{
			if (Mesh->GetBoneIndex(Bones[I])==INDEX_NONE) continue;
			const FVector End = P + (Mesh->GetSocketLocation(Bones[I])-P).GetClampedToMaxSize(Radius*1.6f);
			FVector Prev = P;
			for (int32 J = 1; J<=7; ++J)
			{
				const FVector Next = FMath::Lerp(P,End,J/7.)+N*7 + R.VRand()*(J==7 ? 0 : 4);
				const FVector Axis = (Next-Prev).Cross(N).GetSafeNormal(UE_SMALL_NUMBER,Y);
				Line(Light,Prev,Next,Axis*2.7,W.Tint,Fade*.46f);
				Line(Light,Prev,Next,Axis*.74,FLinearColor(.8f,.75f,1),Fade*.88f);
				Prev = Next;
			}
		}
	}
	if (W.Kind == 1 && T<1.f)
	{
		const FVector Lag = (W.Previous-P).GetClampedToMaxSize(12.);
		for (int32 I=0; I < (W.bStrong ? 11 : 4); ++I)
		{
			const FVector Base = P+N*3+X*(FMath::Sin(I*8.f)*Radius*.43)+Y*(FMath::Cos(I*4.f)*Radius*.25);
			const FVector Tip = Base+Z*(Radius*(.22+.32*FMath::Frac(I*.64f+Age*3)))+Lag+X*(5*FMath::Sin(Age*29+I));
			Light.Star((Base+Tip)*.5,(Tip-Base)*.7,X*5,W.Tint,Fade*.58f);
			Dark.Star(Tip+Z*9+Lag,X*12,Z*17,FLinearColor(.014f,.004f,.002f),Fade*.38f);
		}
	}
	W.Previous = P;
	// A killed target releases only the initial packet. Late ice fractures
	// otherwise track the falling pose until the individual fragments detach.
	if (W.Kind>=0 && (!W.bDead || W.Emitted==0))
	{
		const int32 Total = FMath::RoundToInt((W.bStrong ? 24 : 7)*Density);
		while (W.Emitted < Total)
		{
			const float Delay = W.bDead || !W.bStrong ? 0.f : .48f*W.Emitted/Total;
			if (Age < Delay) break;
			FRandomStream R(W.Seed + 137 * (++W.Emitted));
			const FVector D = X*R.FRandRange(-1,1) + Y*R.FRandRange(-.58f,.58f);
			const FVector V = (N+D*1.56)*R.FRandRange(43,155)+Z*(W.Kind==1 ? 119 : 52);
			if (W.Chips.Num()>=64) W.Chips.RemoveAt(0,1,EAllowShrinking::No);
			W.Chips.Add({P+D*(Radius*.42),V,W.Tint,W.Start+Delay,float(R.FRandRange(.18f,.41f)),
				float(R.FRandRange(1.3f,W.bStrong ? 5.2f : 2.9f)), W.Kind});
		}
	}
	W.Chips.RemoveAllSwap([Now](const auto& C){return Now-C.Born >= C.Life;});
	for (const auto& C : W.Chips)
	{
		const float A = float(Now-C.Born);
		const float K = 1.f-A/C.Life;
		const FVector Q = C.P + C.Velocity*A - Z*(C.Kind==1 ? 28 : 414)*A*A;
		const FVector Axis = C.Velocity.GetSafeNormal();
		const FVector Side = Z.Cross(Axis).GetSafeNormal().RotateAngleAxis(A*735,Axis)*C.Size;
		const FVector Tip = Axis*C.Size*2;
		if (C.Kind==0 || C.Kind==3)
		{
			const int32 B = Glass.V.Num();
			Glass.Point(Q+Tip,C.Color,K*.84f);
			Glass.Point(Q+Side,C.Color*.24f,K);
			Glass.Point(Q-Tip*.6,FLinearColor(.7f,.85f,1),K*.65f);
			Glass.Point(Q+Axis.Cross(Side)*.8,C.Color*.09f,K*.9f);
			Glass.Indices.Append({B,B+1,B+2,B,B+2,B+3,B,B+3,B+1});
		}
		Light.Star(Q,Tip*1.7,Side*.58,C.Color,.68f*K);
	}
	if (T>=1.f && W.Chips.IsEmpty() && W.Cuts.IsEmpty()) { Restore(); return; }
	if (!Surface && (!Dark.V.IsEmpty() || !Light.V.IsEmpty() || !Glass.V.IsEmpty()))
	{
		Surface = NewObject<UProceduralMeshComponent>(Fighter,NAME_None,RF_Transient);
		Surface->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Surface->SetGenerateOverlapEvents(false);
		Surface->SetCanEverAffectNavigation(false);
		Surface->SetCastShadow(false);
		Surface->SetMaterial(0,Ink);
		Surface->SetMaterial(1,Glow);
		Surface->SetMaterial(2,Prism);
		Surface->RegisterComponent();
	}
	if (Surface)
	{
		Dark.Apply(Surface,0);
		Light.Apply(Surface,1);
		Glass.Apply(Surface,2);
	}
}

void UGhostHitFlashComponent::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
	Super::TickComponent(Delta,Type,Tick);
	if (Wound) Paint(GetWorld()->GetAudioTimeSeconds());
}

void UGhostHitFlashComponent::ClearExecution()
{
	if (Wound && Wound->bExecution)
	{
		Wound->Chips.Reset();
		Wound->Peak = 0.f;
		if (Wound->Cuts.IsEmpty()) Restore();
	}
}

void UGhostHitFlashComponent::Restore()
{
	for (auto& Pair : Saved)
		if (IsValid(Pair.Key) && Pair.Key->GetOverlayMaterial() == Overlay) Pair.Key->SetOverlayMaterial(Pair.Value);
	Saved.Reset();
	Wound.Reset();
	if (IsValid(Surface)) Surface->ClearAllMeshSections();
	SetComponentTickEnabled(false);
}

void UGhostHitFlashComponent::EndPlay(EEndPlayReason::Type Reason)
{
	Restore();
	Super::EndPlay(Reason);
}
