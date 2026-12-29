#include "Feedback/GhostWeaponFXComponent.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "Components/DecalComponent.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "NiagaraSystem.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"

struct FGhostImpactFX
{
	struct FPrint
	{
		FVector Point, Normal, Direction;
		double Due;
		float Size, Seed;
		bool bCrater;
	};
	TArray<FPrint> Pending;
	TArray<TWeakObjectPtr<UDecalComponent>> Prints;
	struct FEmitter
	{
		TWeakObjectPtr<UNiagaraComponent> Effect;
		double Expiry;
	};
	TArray<FEmitter> Emitters;
	TWeakObjectPtr<UNiagaraComponent> Ribbon;
	uint32 Stroke = 0;
	double LastShock = -1.;

	UNiagaraComponent* Spawn(UWorld* World, UNiagaraSystem* FX, FVector P, FVector Direction,
		FLinearColor Color, float Size, float Intensity, float Lifetime)
	{
		const float Quality = GhostFeedback::ParticleScale();
		if (!FX || Quality <= 0.f) return nullptr;
		// Configure the very first burst before Niagara simulates a frame.
		auto* C = UNiagaraFunctionLibrary::SpawnSystemAtLocation(World,FX,P,FRotator::ZeroRotator,
			FVector::OneVector,true,false,ENCPoolMethod::None,false);
		if (!C) return nullptr;
		C->SetVariableLinearColor(TEXT("User.Color"),Color);
		C->SetVariableFloat(TEXT("User.Size"),Size);
		C->SetVariableVec3(TEXT("User.Direction"),Direction.GetSafeNormal(UE_SMALL_NUMBER,FVector::UpVector));
		C->SetVariableFloat(TEXT("User.Intensity"),FMath::Clamp(Intensity*FMath::Sqrt(Quality),.15f,2.6f));
		C->Activate(true);
		// Even if the artist changes the system to loop, the cue still owns
		// its end. A stroke instead ends at the final evaluated edge sample.
		Emitters.Add({C,World->GetTimeSeconds()+Lifetime});
		return C;
	}

	void Project(UWorld* World, UMaterialInterface* Material, const FPrint& Print)
	{
		if (!Material || !GhostFeedback::Ground()) return;
#if WITH_EDITOR
		const TCHAR* Cmd = FCommandLine::Get();
		if (FParse::Param(Cmd,Print.bCrater ? TEXT("GhostNoCrater") : TEXT("GhostNoStains"))) return;
#endif
		const FVector Normal = Print.Normal.GetSafeNormal();
		FVector Along = FVector::VectorPlaneProject(Print.Direction,Normal);
		if (!Along.Normalize())
		{
			FVector Across;
			Normal.FindBestAxisVectors(Along,Across);
		}
		const FRotator R = FRotationMatrix::MakeFromXY(-Normal,Along).Rotator();
		const float S = Print.Size;
		// Register the instance once, with its final mask and surface parameters.
		auto* MID = UMaterialInstanceDynamic::Create(Material,World);
		if (!MID) return;
		const float Roughness = Print.bCrater ? .94f : .11f+.16f*Print.Seed;
		MID->SetVectorParameterValue(TEXT("Mark"),FLinearColor(Print.Seed,Print.bCrater ? 1.f : 0.f,.98f));
		MID->SetScalarParameterValue(TEXT("Roughness"),Roughness);
#if WITH_EDITOR
		if (FParse::Param(Cmd,TEXT("GhostPrintLog")))
			UE_LOG(LogTemp,Display,TEXT("GHOST_PRINT frame=%llu material=%s compiling=%d crater=%d seed=%.3f roughness=%.2f fade=%.3f"),
				GFrameCounter,*Material->GetPathName(),Material->IsCompiling(),Print.bCrater,Print.Seed,Roughness,Print.bCrater ? .035f : .07f);
#endif
		auto* Decal = UGameplayStatics::SpawnDecalAtLocation(World,MID,FVector(6.,S,Print.bCrater ? S : S*.68f),Print.Point,R);
		if (!Decal) return;
		Decal->SetSortOrder(Print.bCrater ? 1 : 2);
		Decal->SetFadeScreenSize(.0009f);
		Decal->SetFadeIn(0.f,Print.bCrater ? .035f : .07f);
		Decal->SetFadeOut(Print.bCrater ? 6.f : 32.f,Print.bCrater ? 1.75f : 6.f,false);
		Prints.RemoveAll([](const auto& C){ return !C.IsValid(); });
		if (Prints.Num() >= 48)
		{
			Prints[0]->DestroyComponent();
			Prints.RemoveAt(0);
		}
		Prints.Add(Decal);
	}
};

void UGhostWeaponFXComponent::PrepareImpactFX()
{
	ImpactFX = MakeShared<FGhostImpactFX>();
	ShockFX = LoadObject<UNiagaraSystem>(nullptr,TEXT("/Game/Combat/FX/Niagara/NS_GroundShock.NS_GroundShock"));
	RibbonFX = LoadObject<UNiagaraSystem>(nullptr,TEXT("/Game/Combat/FX/Niagara/NS_BladeRibbon.NS_BladeRibbon"));
	SprayFX = LoadObject<UNiagaraSystem>(nullptr,TEXT("/Game/Combat/FX/Niagara/NS_BloodSpray.NS_BloodSpray"));
	PrintMaterial = GhostFeedback::Material(TEXT("M_GhostResidue"));
#if WITH_EDITOR
	// On-demand shaders can be missing even when IsCompiling() is false.
	// Complete the shared decal before its first draw, never on a combat hit.
	if (PrintMaterial) PrintMaterial->EnsureIsComplete();
#endif
}

void UGhostWeaponFXComponent::ResetImpactFX()
{
	if (!ImpactFX) return;
	for (auto& Decal : ImpactFX->Prints) if (Decal.IsValid()) Decal->DestroyComponent();
	for (auto& Entry : ImpactFX->Emitters)
		if (auto* C = Entry.Effect.Get()) C->DeactivateImmediate();
	*ImpactFX = FGhostImpactFX{};
}

void UGhostWeaponFXComponent::UpdateImpactFX()
{
	if (!GhostFeedback::Trails() || GhostFeedback::ParticleScale() <= 0.f) EndRibbon();
	auto& Pending = ImpactFX->Pending;
	const double Now = GetWorld()->GetTimeSeconds();
	ImpactFX->Emitters.RemoveAllSwap([&](const auto& Entry)
	{
		auto* C = Entry.Effect.Get();
		if (!C) return true;
		if (C == ImpactFX->Ribbon.Get() || Now < Entry.Expiry) return false;
		C->DeactivateImmediate();
		return true;
	});
	for (int32 I=Pending.Num()-1; I>=0; --I)
	{
		if (Pending[I].Due>Now) continue;
		ImpactFX->Project(GetWorld(),PrintMaterial,Pending[I]);
		Pending.RemoveAtSwap(I,1,EAllowShrinking::No);
	}
}

void UGhostWeaponFXComponent::EndRibbon()
{
	if (!ImpactFX) return;
	if (auto* C = ImpactFX->Ribbon.Get())
	{
		for (auto& Entry : ImpactFX->Emitters)
			if (Entry.Effect.Get() == C) Entry.Expiry = GetWorld()->GetTimeSeconds()+.24;
		C->Deactivate();
	}
	ImpactFX->Ribbon.Reset();
}

void UGhostWeaponFXComponent::BladeSample(FVector Base, FVector Tip, uint32 Stroke, FLinearColor Color, float Energy)
{
	if (!GhostFeedback::Trails() || !ImpactFX || GhostFeedback::ParticleScale()<=0.f) return;
	const FVector Axis = Tip-Base;
	if (Axis.SizeSquared()<1.) { EndRibbon(); return; }
	const FVector Center = (Base+Tip)*.5;
	const FVector Direction = Axis.GetSafeNormal();
	if (ImpactFX->Stroke != Stroke) EndRibbon();
	if (auto* Ribbon = ImpactFX->Ribbon.Get())
	{
		Ribbon->SetWorldLocation(Center);
		Ribbon->SetVariableVec3(TEXT("User.Direction"),Direction);
	}
	else
	{
		ImpactFX->Stroke = Stroke;
		ImpactFX->Ribbon = ImpactFX->Spawn(GetWorld(),RibbonFX,Center,Direction,Color,
			FMath::Clamp(float(Axis.Size())/60.f,.48f,2.2f),Energy,.24f);
	}
}

void UGhostWeaponFXComponent::GroundShock(FVector Center, FVector Direction, float Radius, FLinearColor Color, float Energy)
{
	if (!ImpactFX || !GhostFeedback::Ground()) return;
	const double Now = GetWorld()->GetTimeSeconds();
	if (Now-ImpactFX->LastShock<.08) return;
	FHitResult Floor;
	const FVector Z = FVector::UpVector;
	if (!GetWorld()->LineTraceSingleByObjectType(Floor,Center+Z*38.,Center-Z*220.,
		FCollisionObjectQueryParams(ECC_WorldStatic)) || Floor.ImpactNormal.Z<.6) return;
	ImpactFX->LastShock = Now;
	const float Size = FMath::Clamp(Radius,96.f,300.f);
	ImpactFX->Spawn(GetWorld(),ShockFX,Floor.ImpactPoint+Floor.ImpactNormal*4.,Floor.ImpactNormal,Color,Size/145.f,Energy,.94f);
	ImpactFX->Project(GetWorld(),PrintMaterial,{Floor.ImpactPoint,Floor.ImpactNormal,Direction,Now,
		Size*.87f,FMath::Frac(float(Now)*1.72f),true});
}

void UGhostWeaponFXComponent::BloodSpray(const FGhostResolvedHit& Hit, FVector Origin)
{
	if (!ImpactFX || (Hit.bArmored && !Hit.bBrokePoise && !Hit.bKilled)) return;
	const auto& C = Hit.Contact;
	const auto& Cue = Hit.Cue;
	const FVector Z = FVector::UpVector;
	const FVector Push = C.AttackDirection.GetSafeNormal(UE_SMALL_NUMBER,-OwnerCharacter->GetActorForwardVector());
	const FVector Cut = C.SlashDirection.GetSafeNormal(UE_SMALL_NUMBER,Push);
	const FVector Side = Z.Cross(Push).GetSafeNormal(UE_SMALL_NUMBER,OwnerCharacter->GetActorRightVector());
	const bool bBlunt = Cue.Weapon == EGhostWeaponFeel::Fist || Cue.Weapon == EGhostWeaponFeel::Enemy;
	const FVector Dir = (Push*.52 + Cut*(bBlunt ? .23 : .82) + Z*.29).GetSafeNormal(UE_SMALL_NUMBER,Push);
	const float Factor = Hit.bKilled ? 1.8f : Hit.bBrokePoise || Hit.WoundStacks ? 1.46f :
		Cue.bSlam || Cue.bHeavy || Cue.bCharged ? 1.18f : Cue.bRapid ? .53f : .81f;
	const float Size = Factor * (bBlunt ? .87f : 1.f);
	const float Energy = FMath::Clamp(Factor*Cue.Strength,.4f,2.5f);
	if (GhostFeedback::Contact())
		ImpactFX->Spawn(GetWorld(),SprayFX,Origin,Dir,FLinearColor(.61f,.0015f,.009f),Size,Energy,.61f);
	if (!GhostFeedback::Ground()) return;
	// Follow a few ballistic paths through the level. The first wall or floor
	// along each arc receives the stain, timed to the falling spray in game time.
	const double Now = GetWorld()->GetTimeSeconds();
	FRandomStream Stream(int32(Hit.AttackSerial*397u+C.HitIndex*47u));
	const int32 Count = Hit.bKilled ? 8 : Factor>1.f ? 5 : Cue.bRapid ? 1 : 3;
	for (int32 I=0; I<Count && ImpactFX->Pending.Num()<48; ++I)
	{
		const FVector Velocity = (Dir*Stream.FRandRange(95.f,270.f) + Side*Stream.FRandRange(-110.f,110.f))*
			(I ? Size : .33f) + Z*Stream.FRandRange(-86.f,87.f);
		FVector From = Origin;
		constexpr float Step = .08f;
		for (int32 J=1; J<=22; ++J)
		{
			const float T = Step*J;
			const FVector To = Origin+Velocity*T+Z*(.5f*GetWorld()->GetGravityZ()*T*T);
			FHitResult Contact;
			if (GetWorld()->LineTraceSingleByObjectType(Contact,From,To,FCollisionObjectQueryParams(ECC_WorldStatic)))
			{
				const float Radius = Size*(I ? Stream.FRandRange(9.f,31.f) : 49.f);
				ImpactFX->Pending.Add({Contact.ImpactPoint,Contact.ImpactNormal,Velocity,Now+T-Step*(1.f-Contact.Time),
					Radius,Stream.FRand(),false});
				break;
			}
			From = To;
		}
	}
}
