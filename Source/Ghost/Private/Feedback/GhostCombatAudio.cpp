#include "Feedback/GhostCombatAudioProfile.h"
#include "Feedback/GhostWeaponFXComponent.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "Feedback/GhostGuardFeedbackProfile.h"
#include "Characters/GhostBossCharacter.h"
#include "Characters/GhostHordeFighter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostPartyComponent.h"
#include "Components/AudioComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Ghost/Ghost.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/PackageName.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundBase.h"

namespace GhostFoley
{
using Layer = EGhostFoley;
using Weapon = EGhostWeaponFeel;
static TAutoConsoleVariable<int32> Enabled(TEXT("Ghost.Feedback.Foley"), 1,
	TEXT("Body, weapon and character layers. 0 restores the original impact mix."));

static bool IsMage(const AActor* Actor)
{
	if (Actor->IsA<AGhostRangedEnemyCharacter>()) return true;
	const auto* Party = Actor->FindComponentByClass<UGhostPartyComponent>();
	return Party && Party->IsMage();
}

#if !UE_BUILD_SHIPPING
static float Pan(const UWorld& World, FVector Point)
{
	const auto* Player = World.GetFirstPlayerController();
	if (!Player) return 0.f;
	FVector Eye;
	FRotator View;
	Player->GetPlayerViewPoint(Eye,View);
	return float(View.UnrotateVector(Point-Eye).GetSafeNormal().Y);
}
#endif
}

// Each source has a separate budget from the existing elemental and weapon effects.
// Timing, impact selection and randomization never depend on an audio device being present.
struct FGhostFoleyMixer
{
	using Layer = EGhostFoley;
	struct FPlaying
	{
		TWeakObjectPtr<UAudioComponent> Sound;
		float Priority;
		bool bPressure;
	};
	struct FTail
	{
		double At;
		FVector Position;
		Layer Type;
		float Gain, Pitch;
	};
	TWeakObjectPtr<AActor> Source;
	TWeakObjectPtr<UGhostCombatAudioProfile> Profile;
	TArray<FPlaying> Playing;
	TArray<FTail> Delayed;
	TMap<Layer,int32> LastVariation;
	FRandomStream Random;
	uint64 LastBurstWindow = MAX_uint64;
	double NextVoice = -1.;
	double LastAccent = -1.;
	double LastPull = -1.;

	FGhostFoleyMixer(AActor& Actor, UGhostCombatAudioProfile& Mix)
		: Source(&Actor), Profile(&Mix), Random(int32(GetTypeHash(Actor.GetFName()))) {}

	bool Active() const
	{
		return GhostFoley::Enabled.GetValueOnGameThread()!=0 && Source.IsValid() && Profile.IsValid();
	}

	void Play(Layer Type, FVector Point, float Gain, float Pitch = 1.f)
	{
		const auto* Family = Profile->Layers.Find(Type);
		if (!Family || Family->Variations.IsEmpty()) return;
		Gain *= Profile->Gain * Family->Gain;
		if (Gain<=.001f) return;
		// Draw from N-1 alternatives without rerolling, including two-variation families.
		const int32 N = Family->Variations.Num();
		const int32* Previous = LastVariation.Find(Type);
		const bool bSkip = Previous && N>1 && Family->Variations.IsValidIndex(*Previous);
		int32 Index = Random.RandRange(0,bSkip ? N-2 : N-1);
		if (bSkip && Index>=*Previous) ++Index;
		LastVariation.Add(Type,Index);
		auto* Wave = Family->Variations[Index].Get();
		if (!Wave) return;
		Pitch *= 1.f+Random.FRandRange(-Family->PitchSpread,Family->PitchSpread);

		Playing.RemoveAll([](const FPlaying& V){ return !V.Sound.IsValid() || !V.Sound->IsPlaying(); });
		// Warnings and execution cues have independent channels. Retain other decisive beats
		// even if a louder succession of ordinary hits would otherwise evict them.
		const bool bPressure = Type==Layer::ImpactSub || Type==Layer::ImpactBody;
		if (bPressure)
		{
			// Keep only one fundamental per attacker. A previous bass tail can
			// otherwise cancel or double the next strike on a fast combo.
			for (int I=Playing.Num()-1; I>=0; --I)
			{
				if (!Playing[I].bPressure) continue;
				Playing[I].Sound->FadeOut(.021f,0.f);
				Playing.RemoveAtSwap(I);
			}
		}
		const float Priority = Gain + (bPressure || Type==Layer::Parry || Type==Layer::Fall || Type==Layer::Burst ? 2.f : 0.f);
		if (Playing.Num()>=FMath::Max(1,Profile->MaxVoices))
		{
			int32 Quiet = 0;
			for (int32 I=1; I<Playing.Num(); ++I) if (Playing[I].Priority<Playing[Quiet].Priority) Quiet = I;
			if (Priority<Playing[Quiet].Priority) return;
			Playing[Quiet].Sound->FadeOut(.018f,0.f);
			Playing.RemoveAtSwap(Quiet);
		}
		if (auto* Voice = UGameplayStatics::SpawnSoundAtLocation(Source.Get(), Wave, Point, FRotator::ZeroRotator,
			Gain, Pitch, 0.f, Profile->Attenuation.Get()))
			Playing.Add({Voice,Priority,bPressure});
#if !UE_BUILD_SHIPPING
		if (FParse::Param(FCommandLine::Get(),TEXT("GhostAudioLog")))
			UE_LOG(LogTemp,Display,TEXT("GHOST_SFX frame=%llu id=%s volume=%.3f pitch=%.3f pan=%.3f"),
				GFrameCounter,*Wave->GetName(),Gain,Pitch,GhostFoley::Pan(*Source->GetWorld(),Point));
#endif
	}

	void Impact(Layer Material, FVector Point, bool bHeavy, float Gain)
	{
		// The reflections are delayed in the stem itself (first return at
		// 19 ms), so even a hitch cannot move them relative to the attack.
		Play(Material,Point,Gain*(bHeavy ? .81f : .66f),bHeavy ? .91f : 1.f);
		Play(bHeavy ? Layer::ImpactSub : Layer::ImpactBody,Point,Gain*(bHeavy ? .76f : .54f));
		Play(bHeavy ? Layer::ImpactVault : Layer::ImpactRoom,Point,Gain*(bHeavy ? .47f : .28f),
			Material==Layer::ImpactMetal ? 1.16f : .95f);
	}

	void Voice(bool bPain, bool bStrong, bool bDeath = false)
	{
		const double Now = Source->GetWorld()->GetAudioTimeSeconds();
		if (!bDeath && Now<NextVoice) return;
		const bool bBoss = Source->IsA<AGhostBossCharacter>();
		const bool bMage = GhostFoley::IsMage(Source.Get());
		const Layer Type = bBoss ? Layer::Beast : bMage ? (bPain ? Layer::HurtF : Layer::ExhaleF)
			: (bPain ? Layer::HurtM : Layer::ExhaleM);
		const float Gain = bDeath ? .58f : bStrong ? (bPain ? .46f : .34f) : bPain ? .21f : .18f;
		const float Pitch = bBoss ? .92f : bDeath ? .88f : !bMage && bPain ? .94f : 1.f;
		Play(Type,Source->GetActorLocation(),Gain,Pitch);
		NextVoice = Now + (bBoss ? FMath::Max(Profile->VoiceGap,1.1f) : Profile->VoiceGap);
	}
};

void UGhostWeaponFXComponent::PrepareFoley()
{
	if (!Combat || GetNetMode()==NM_DedicatedServer) return;
	if (!AudioProfile && FPackageName::DoesPackageExist(TEXT("/Game/Combat/Data/DA_CombatAudio")))
		AudioProfile = LoadObject<UGhostCombatAudioProfile>(nullptr,TEXT("/Game/Combat/Data/DA_CombatAudio.DA_CombatAudio"));
	if (!AudioProfile)
	{
		static bool bWarned = false;
		if (!bWarned)
		{
			bWarned = true;
			UE_LOG(LogGhost,Warning,TEXT("Combat foley profile /Game/Combat/Data/DA_CombatAudio is missing; run Ghost.BuildCombatAudioBus."));
		}
		return;
	}
	Foley = MakeShared<FGhostFoleyMixer>(*OwnerCharacter,*AudioProfile);
	Combat->OnResolvedHit.AddUObject(this,&UGhostWeaponFXComponent::HitFoley);
	Combat->OnPerfectClash.AddUniqueDynamic(this,&UGhostWeaponFXComponent::ClashFoley);
}

float UGhostWeaponFXComponent::OriginalImpactGain() const
{
	return Foley && Foley->Active() ? AudioProfile->OriginalImpactGain*.61f : 1.f;
}

void UGhostWeaponFXComponent::ResetFoley()
{
	if (!Foley) return;
	for (auto& Voice : Foley->Playing) if (Voice.Sound.IsValid()) Voice.Sound->Stop();
	Foley->Playing.Reset();
	Foley->Delayed.Reset();
	Foley->LastBurstWindow = MAX_uint64;
	Foley->NextVoice = Foley->LastAccent = Foley->LastPull = -1.;
}

void UGhostWeaponFXComponent::UpdateFoley()
{
	if (!Foley) return;
	if (!Foley->Active())
	{
		if (!Foley->Playing.IsEmpty() || !Foley->Delayed.IsEmpty()) ResetFoley();
		return;
	}
	if (Foley->Delayed.IsEmpty()) return;
	const double Now = GetWorld()->GetAudioTimeSeconds();
	for (int32 I=Foley->Delayed.Num()-1; I>=0; --I)
	{
		const auto Tail = Foley->Delayed[I];
		if (Tail.At>Now) continue;
		Foley->Delayed.RemoveAtSwap(I);
		Foley->Play(Tail.Type,Tail.Position,Tail.Gain,Tail.Pitch);
	}
}

void UGhostWeaponFXComponent::SwingFoley(const FGhostMoveDefinition& Move)
{
	using namespace GhostFoley;
	if (!Foley || !Foley->Active() || Move.Hits.IsEmpty() || Move.Action==EGhostAction::Shoot ||
		Move.Action==EGhostAction::DiveLand || !Move.Hits[0].Presentation) return;
	const auto& Cue = Move.Hits[0].Presentation->Cue;
	const bool bStrong = Cue.bHeavy || Cue.bLaunch || Cue.bCounter || Cue.bCharged;
	const FVector Point = OwnerCharacter->GetActorLocation();
	if (Cue.Weapon==Weapon::Katana || Cue.Weapon==Weapon::Orbit)
		Foley->Play(Layer::Edge,Point,bStrong ? .57f : .38f,bStrong ? .85f : 1.f);
	else if (Cue.Weapon==Weapon::Axe || Cue.Weapon==Weapon::Boss)
		Foley->Play(Layer::AxeWind,Point,bStrong ? .65f : .47f,bStrong ? .83f : 1.f);
	if (bStrong || (Cue.Weapon!=Weapon::Gun && !Cue.bRapid && Foley->Random.FRand()<.32f))
		Foley->Voice(false,bStrong);
}

void UGhostWeaponFXComponent::ClashFoley(const FGhostHitContext& Contact)
{
	if (Foley && Foley->Active()) Foley->Impact(EGhostFoley::ImpactMetal,Contact.ImpactPoint,true,.84f);
}

void UGhostWeaponFXComponent::GuardFoley(const FGhostGuardResult& Result, float Gain)
{
	// The parry already plays once through ClashFoley.
	if (!Foley || !Foley->Active() || Result.Outcome == EGhostGuardOutcome::Parry) return;
	using Layer = EGhostFoley;
	const bool bBreak = Result.Outcome == EGhostGuardOutcome::Break;
	const bool bHeavy = Result.IsHeavy() || bBreak;
	const FVector Body = OwnerCharacter->GetActorLocation();
	const bool bArms = Result.Style == EGhostGuardStyle::Fist;
	Foley->Impact(bArms ? Layer::ImpactBone : Layer::ImpactMetal,Result.Contact.ImpactPoint,
		bHeavy,(bBreak ? 1.12f : .82f)*Gain);
	if (Gain < .4f) return;
	// Cloth and footfall follow the shoulders and the retreating foot.
	Foley->Play(Layer::Edge,Body,(bHeavy ? .22f : .13f)*Gain,.69f);
	if (bHeavy || Gain > .9f) Foley->Voice(false,bHeavy);
	if (bHeavy)
	{
		const FVector At = Body - FVector::UpVector*OwnerCharacter->GetSimpleCollisionHalfHeight();
		const double Step = GetWorld()->GetAudioTimeSeconds() + (bBreak ? .125 : .072);
		Foley->Delayed.Add({Step,At,Layer::Fall,(bBreak ? .31f : .21f)*Gain,1.25f});
	}
}

void UGhostWeaponFXComponent::HitFoley(const FGhostResolvedHit& Hit)
{
	using namespace GhostFoley;
	const auto& Contact = Hit.Contact;
	// Both combatants receive OnResolvedHit. Route the whole mix once from the attacker.
	if (!Foley || !Foley->Active() || Contact.Attacker!=OwnerCharacter || !IsValid(Contact.Victim.Get())) return;
	// Executions use the scene's kill frame to fire the dedicated rupture.
	if (Hit.bKilled && UGhostExecutionComponent::Occupied(OwnerCharacter)) return;
	auto& Mix = *Foley;
	auto* Receiver = Contact.Victim->FindComponentByClass<UGhostWeaponFXComponent>();
	const auto& Cue = Hit.Cue;
	const auto At = Contact.ImpactPoint;
	const bool bGun = Cue.Weapon==Weapon::Gun;
	const bool bAxe = Cue.Weapon==Weapon::Axe;
	const bool bBoss = Contact.Victim->IsA<AGhostBossCharacter>();
	const bool bStrong = Hit.bKilled || Hit.bBrokePoise || Cue.bHeavy || Cue.bCharged ||
		Cue.bLaunch || Cue.bCounter || Cue.bSlam || Hit.WoundStacks>0;
	const bool bBone = bAxe || Cue.bSlam || Cue.Weapon==Weapon::Fist || Cue.Weapon==Weapon::Enemy;
	const Layer Material = Hit.bArmored || Hit.bBrokePoise ? Layer::ImpactMetal :
		bBone ? Layer::ImpactBone : Layer::ImpactFlesh;
	// A cleave can touch an unmarked enemy before reaching the first open wound.
	const uint64 Window = (uint64(Hit.AttackSerial)<<32) | uint32(Contact.HitIndex);
	if (Hit.WoundStacks>0 && Mix.LastBurstWindow!=Window)
	{
		Mix.LastBurstWindow = Window;
		Mix.Play(Layer::Burst,Contact.Victim->GetActorLocation(),FMath::Min(.75f,.46f+.07f*Hit.WoundStacks),.93f);
	}
	// The resolver chooses one accent per attack window. Keep the rest audible at their own location.
	if (!Hit.bFirstInWindow)
	{
		Mix.Play(Material,At,AudioProfile->SecondaryGain);
		return;
	}
	const double Now = GetWorld()->GetAudioTimeSeconds();
	const float Spacing = FMath::SmoothStep(0.f,.135f,float(Now-Mix.LastAccent));
	Mix.LastAccent = Now;
	const float Level = (.50f + .50f*Spacing) * (Cue.bRapid ? .71f : 1.f);
	const bool bBlade = Cue.Weapon==Weapon::Katana || Cue.Weapon==Weapon::Orbit || Cue.Weapon==Weapon::Ember || Cue.Weapon==Weapon::Boss;
	Mix.Impact(Material,At,bStrong,Level*(Hit.bKilled || Hit.bBrokePoise ? 1.15f : 1.f));
	// Leave a little of each weapon's original texture under the material.
	if (bGun)
		Mix.Play(Layer::Tissue,At,.29f*Level);
	if (bAxe)
	{
		Mix.Play(Layer::Chop,At,.36f*Level,bStrong ? .86f : 1.f);
		if (Now-Mix.LastPull>.34 && !Cue.bRapid)
		{
			Mix.Delayed.Add({Now+(bStrong ? .23 : .15),At,Layer::Pull,.41f*Level,.94f});
			Mix.LastPull = Now;
		}
	}
	else if (bBlade && !Hit.bArmored)
		Mix.Play(bStrong ? Layer::Tear : Layer::Cut,At,.28f*Level);
	if (Hit.Ignition>0 && Hit.bArmored)
		Mix.Play(Layer::Tear,At,.35f*Level,1.15f);
	if (Receiver && Receiver->Foley && Receiver->Foley->Active())
	{
		auto& Body = *Receiver->Foley;
		if (Hit.bKilled || Hit.bBrokePoise || (bStrong && !Hit.bArmored) ||
			(!bGun && !Cue.bRapid && !Hit.bArmored && Mix.Random.FRand()<AudioProfile->LightPainChance))
			Body.Voice(true,bStrong,Hit.bKilled);
		if (Hit.bKilled)
			Body.Delayed.Add({Now+(bBoss ? .48 : .32),Contact.Victim->GetActorLocation(),Layer::Fall,
				bBoss ? .82f : .62f,bBoss ? .67f : .9f});
	}
}
