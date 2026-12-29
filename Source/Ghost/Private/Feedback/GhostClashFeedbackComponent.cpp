#include "Feedback/GhostClashFeedbackComponent.h"
#include "Characters/GhostRivalCharacter.h"

#include "Characters/GhostCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostGuardComponent.h"
#include "Combat/GhostPoiseComponent.h"
#include "Components/AudioComponent.h"
#include "Core/CameraShakeAsset.h"
#include "Engine/World.h"
#include "Feedback/GhostClashProfile.h"
#include "Feedback/GhostCombatAudioBus.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "Feedback/GhostCombatFeedbackComponent.h"
#include "Feedback/GhostWeaponFXComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "ProceduralMeshComponent.h"
#include "Sound/SoundBase.h"

UGhostClashFeedbackComponent::UGhostClashFeedbackComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

void UGhostClashFeedbackComponent::BeginPlay()
{
	Super::BeginPlay();
	Hero = Cast<AGhostCharacter>(GetOwner());
	if (!Hero || Hero->GetNetMode() == NM_DedicatedServer) return;
	Combat = Hero->FindComponentByClass<UGhostCombatComponent>();
	if (!Profile)
		Profile = LoadObject<UGhostClashProfile>(nullptr, TEXT("/Game/Combat/Data/DA_ClashFeedback.DA_ClashFeedback"));
	if (!Combat || !Profile) return;
	Guard = Hero->FindComponentByClass<UGhostGuardComponent>();
	if (Guard.IsValid()) Guard->OnGuardImpact.AddUObject(this, &UGhostClashFeedbackComponent::GuardImpact);
	Combat->OnResolvedHit.AddUObject(this, &UGhostClashFeedbackComponent::ContactRumble);
	Combat->OnGunFired.AddUObject(this, &UGhostClashFeedbackComponent::FireRumble);
	Combat->OnPauseWindow.AddUniqueDynamic(this, &UGhostClashFeedbackComponent::PauseWindow);
	Combat->OnCombatReset.AddUniqueDynamic(this, &UGhostClashFeedbackComponent::ResetEffects);
	Hero->ReceiveControllerChangedDelegate.AddUniqueDynamic(this, &UGhostClashFeedbackComponent::ControllerChanged);
}

void UGhostClashFeedbackComponent::EndPlay(EEndPlayReason::Type Reason)
{
	if (Guard.IsValid()) Guard->OnGuardImpact.RemoveAll(this);
	if (IsValid(Combat))
	{
		Combat->OnResolvedHit.RemoveAll(this);
		Combat->OnGunFired.RemoveAll(this);
		Combat->OnPauseWindow.RemoveDynamic(this, &UGhostClashFeedbackComponent::PauseWindow);
		Combat->OnCombatReset.RemoveDynamic(this, &UGhostClashFeedbackComponent::ResetEffects);
	}
	if (IsValid(Hero))
		Hero->ReceiveControllerChangedDelegate.RemoveDynamic(this, &UGhostClashFeedbackComponent::ControllerChanged);
	ResetEffects();
	Super::EndPlay(Reason);
}

void UGhostClashFeedbackComponent::Rumble(float Gain, float Seconds, bool bBass, float Side)
{
	auto* Player = Cast<APlayerController>(Hero->GetController());
	if (!Player || !Player->IsLocalPlayerController()) return;
	if (RumbleOwner.IsValid() && RumbleHandle)
		RumbleOwner->PlayDynamicForceFeedback(0.f,0.f,true,true,true,true,EDynamicForceFeedbackAction::Stop,RumbleHandle);
	RumbleOwner = Player;
	const float Strength = FMath::Clamp(Gain*GhostFeedback::RumbleScale(),0.f,1.f);
	RumbleHandle = Strength <= 0.f ? 0 : Player->PlayDynamicForceFeedback(Strength,Seconds,
		bBass && Side <= 0.f,Side <= 0.f,bBass && Side >= 0.f,Side >= 0.f);
}

void UGhostClashFeedbackComponent::FireRumble(FName Bone, bool bVolley)
{
	if (LastRoundFrame == GFrameCounter) return;
	LastRoundFrame = GFrameCounter;
	Rumble(bVolley ? .42f : .26f, .043f, false, bVolley ? 0.f : Bone == TEXT("hand_l") ? -1.f : 1.f);
	if (Profile) Play(Profile->GunCatch, Hero->GetActorLocation(), .13f, 1.24f);
}

void UGhostClashFeedbackComponent::ContactRumble(const FGhostResolvedHit& Hit)
{
	if (!Hit.bFirstInWindow && !Hit.bBrokePoise) return;
	if (Hit.bBrokePoise) return Rumble(.96f,.155f,true,0.f);
	const auto& Cue = Hit.Cue;
	if (Cue.Weapon == EGhostWeaponFeel::Gun) return;
	const bool bHurt = Hit.Contact.Victim.Get() == Hero.Get();
	const bool bLow = bHurt || Cue.bHeavy || Cue.Weapon == EGhostWeaponFeel::Fist;
	const float Side = Cue.bHeavy ? 0.f : bHurt ? -Cue.Side : Cue.Side;
	Rumble(Cue.Rumble, Cue.bRapid ? .031f : Cue.bHeavy ? .115f : bLow ? .072f : .045f, bLow, Side);
}

void UGhostClashFeedbackComponent::ControllerChanged(APawn* Pawn, AController* OldController, AController* NewController)
{
	ResetEffects();
}

void UGhostClashFeedbackComponent::ResetEffects()
{
	SparksAt = CueAt = -1.;
	Bursts.Reset();
	LastDeflect = LastBlockSound = LastParry = LastBreak = -1.;
	if (IsValid(Surface)) Surface->ClearAllMeshSections();
	for (auto& Sound : Sounds) if (Sound.IsValid()) Sound->Stop();
	Sounds.Reset();
	if (RumbleOwner.IsValid() && RumbleHandle)
		RumbleOwner->PlayDynamicForceFeedback(0.f, 0.f, true, true, true, true, EDynamicForceFeedbackAction::Stop, RumbleHandle);
	RumbleOwner.Reset();
	RumbleHandle = 0;
	SetComponentTickEnabled(false);
}

void UGhostClashFeedbackComponent::Play(USoundBase* Sound, FVector Location, float Gain, float Pitch)
{
	if (!Sound) return;
#if !UE_BUILD_SHIPPING
	if (FParse::Param(FCommandLine::Get(), TEXT("GhostAudioLog")))
		UE_LOG(LogTemp, Display, TEXT("GHOST_SFX frame=%llu id=%s volume=%.3f pitch=%.3f"),
			GFrameCounter, *Sound->GetName(), Gain, Pitch);
#endif
	Sounds.RemoveAll([](const auto& Item){ return !Item.IsValid() || !Item->IsPlaying(); });
	if (Sounds.Num() >= 12)
	{
		Sounds[0]->FadeOut(.015f,0.f);
		Sounds.RemoveAt(0,1,EAllowShrinking::No);
	}
	if (auto* Voice = UGameplayStatics::SpawnSoundAtLocation(this, Sound, Location, FRotator::ZeroRotator, Gain, Pitch))
		Sounds.Add(Voice);
}

namespace GhostClash
{
	static EGhostHitShape ActiveShape(const UGhostCombatComponent& Combat)
	{
		const auto* Set = Combat.CurrentSet();
		const auto* Move = Set ? Set->Find(Combat.CurrentMove()) : nullptr;
		if (Move)
			for (const auto& Hit : Move->Hits)
				if (Hit.Shape != EGhostHitShape::Impact) return Hit.Shape;
		const auto* Light = Set ? Set->Find(Set->GroundLight) : nullptr;
		return Light && !Light->Hits.IsEmpty() ? Light->Hits[0].Shape : EGhostHitShape::Blade;
	}
}

void UGhostClashFeedbackComponent::Assist(const FGhostHitContext& Contact)
{
	auto* Player = Cast<APlayerController>(Hero->GetController());
	if (!Player || !Player->IsLocalPlayerController() || !Profile) return;
	LastParry = -1.;
	SparksAt = GetWorld()->GetAudioTimeSeconds();
	CueAt = -1.;
	bFistClash = GhostClash::ActiveShape(*Combat) == EGhostHitShape::Fist;
	Center = Contact.ImpactPoint;
	const FVector Incoming = Contact.SlashDirection.GetSafeNormal(UE_SMALL_NUMBER, -Hero->GetActorForwardVector());
	Direction = Incoming.MirrorByVector(Contact.ImpactNormal.GetSafeNormal(UE_SMALL_NUMBER, Hero->GetActorForwardVector()));
	const auto* Enemy = Contact.Attacker.Get();
	const auto* Poise = IsValid(Enemy) ? Enemy->FindComponentByClass<UGhostPoiseComponent>() : nullptr;
	bShatter = Poise && Poise->IsBroken();
	if (bShatter)
	{
		BreakPoint = Enemy->GetActorLocation() + Enemy->GetActorForwardVector() * Enemy->GetSimpleCollisionRadius();
		Play(Profile->Shatter, BreakPoint, .47f);
	}
	Play(Profile->Metal, Center, bFistClash ? .53f : .77f, bFistClash ? .87f : 1.f);
	Play(Profile->Thump, Center, bFistClash ? .81f : .56f);
	Play(Profile->Ring, Center, bFistClash ? .31f : .49f);
	if (auto* Camera = Hero->FindComponentByClass<UGhostCombatFeedbackComponent>())
	{
		if (bShatter) Camera->BreakContact(Center, nullptr);
		else Camera->PerfectContact(Center, Profile->ZoomDegrees);
	}
	Rumble(FMath::Max(.86f, Profile->FistRumble), .10f, true, 0.f);
	// The resolver can fire after this frame's component ticks.
	DrawSurface(0.f, -1.f);
	SetComponentTickEnabled(true);
}

void UGhostClashFeedbackComponent::GuardImpact(const FGhostGuardResult& Result)
{
	if (Result.Outcome == EGhostGuardOutcome::None || Result.Outcome == EGhostGuardOutcome::Lethal) return;
	if (!Hero->IsLocallyControlled() || !Hero->IsPlayerControlled() || !Profile) return;
	const bool bParry = Result.Outcome == EGhostGuardOutcome::Parry;
	const bool bBreak = Result.Outcome == EGhostGuardOutcome::Break;
	const bool bHeavy = Result.IsHeavy();
	const auto& Contact = Result.Contact;
	const FVector P = Contact.ImpactPoint;
	const double Now = GetWorld()->GetAudioTimeSeconds();
	if (bParry)
	{
		CueAt = -1.;
		LastParry = Now;
		ParryRole = Result.bShatter ? EGhostCutRole::Normal : Result.Cut;
		if (Result.bIntermediate)
		{
			Play(Profile->Metal,P,.41f,Result.bLeft ? 1.21f : 1.35f);
			Rumble(.32f,.042f,false,Result.bLeft ? -1.f : 1.f);
			EmitSparks(Contact,Result.Style,false,Result.Tuning.Sparks,&Result);
			return;
		}
		if (GhostFeedback::Ground())
			OnRipple.Broadcast(Hero->GetActorLocation(),Profile->RippleRadius,Profile->RippleSeconds);
	}

	if (bBreak)
	{
		LastBreak = Now;
		LastParry = -1.;
	}

	auto* Transient = Result.Tuning.ImpactSound.Get();
	auto* Metal = Transient ? Transient : Profile->Metal.Get();
	const float Motor = Result.Tuning.RumbleScale;
	// One loud transient per cluster. Leave the quieter contacts in the spatial Foley mix.
	const float Gain = bBreak || bParry ? 1.f : .2f + .8f*FMath::SmoothStep(.015f,.125f,float(Now-LastBlockSound));
	if (bParry || bBreak)
	{
		if (auto* Bus = GetWorld()->GetSubsystem<UGhostCombatAudioBus>()) Bus->DuckAccent(bParry ? 1.f : .75f);
		if (bBreak) Play(Transient ? Transient : Profile->Shatter.Get(),P,.65f,.74f);
		else if (Result.bShatter) Play(Profile->Shatter,P,.48f);
		if (bParry)
		{
			Play(Metal,P,.78f,1.08f);
			Play(Profile->Ring,P,.59f,1.06f);
		}
		Play(Profile->Thump,P,bBreak ? .73f : .8f,bHeavy || bBreak ? .78f : .94f);
		Rumble(Motor*(bParry ? 1.f : .91f),bBreak ? .16f : .115f,true,0.f);
	}
	else
	{
		if (Gain > .35f)
		{
			Play(Metal,P,(bHeavy ? .37f : .24f)*Gain,bHeavy ? .72f : .92f);
			if (bHeavy) Play(Profile->Thump,P,.36f*Gain,.82f);
		}
		if (Now-LastParry > .115)
			Rumble(Motor*(bHeavy ? .77f : .4f),bHeavy ? .106f : .047f,bHeavy,Result.bLeft ? -1.f : 1.f);
	}
	if (auto* FX = Hero->FindComponentByClass<UGhostWeaponFXComponent>()) FX->GuardFoley(Result,Gain);
	LastBlockSound = Now;
	EmitSparks(Contact, Result.Style, bHeavy, Result.Tuning.Sparks, &Result);
}

void UGhostClashFeedbackComponent::Deflect(const FGhostHitContext& Contact, EGhostGuardStyle Style, bool bHeavy, float Side)
{
	if (!Hero || !Profile) return;
	const double Now = GetWorld()->GetAudioTimeSeconds();
	// Keep every visible contact, but let simultaneous swings share one thud.
	// A sword guard already emits its own silver shards and metal ring.
	const bool bSword = Contact.Victim && Contact.Victim->IsA<AGhostRivalCharacter>();
	if (!bSword) EmitSparks(Contact, Style, bHeavy, bHeavy ? 17 : 11);
	if (Now - LastDeflect < .045) return;
	const float Gain = .55f + .45f * FMath::SmoothStep(.045f, .15f, float(Now - LastDeflect));
	LastDeflect = Now;
	if (GhostFeedback::Audio())
	{
		Play(Profile->Thump, Contact.ImpactPoint, Gain * (bHeavy ? .56f : .41f), bHeavy ? .76f : .9f);
		if (!bSword && Style != EGhostGuardStyle::Fist)
			Play(Profile->Metal, Contact.ImpactPoint, Gain * .18f, Style == EGhostGuardStyle::Axe ? .68f : .84f);
	}
	if (Now - LastParry > .115 && Now - LastBreak > .16 && Now - LastBlockSound > .055)
		Rumble(bHeavy ? .57f : .35f, bHeavy ? .082f : .048f, bHeavy, bHeavy ? 0.f : Side);
}

void UGhostClashFeedbackComponent::EmitSparks(const FGhostHitContext& Contact, EGhostGuardStyle Style,
	bool bHeavy, int32 Count, const FGhostGuardResult* Defense)
{
	// Keep previous contacts alive during rapid sequences, but cap even pathological overlaps.
	if (Bursts.Num() >= 6)
	{
		const int32 Oldest = Bursts.IndexOfByPredicate([](const FGuardBurst& B)
		{
			return B.Outcome == EGhostGuardOutcome::Block || B.Outcome == EGhostGuardOutcome::None;
		});
		Bursts.RemoveAt(Oldest == INDEX_NONE ? 0 : Oldest,1,EAllowShrinking::No);
	}
	auto& B = Bursts.AddDefaulted_GetRef();
	B.Start = GetWorld()->GetAudioTimeSeconds();
	B.Outcome = Defense ? Defense->Outcome : EGhostGuardOutcome::None;
	B.Style = Style;
	B.bHeavy = bHeavy;
	B.bIntermediate = Defense && Defense->bIntermediate;
	B.Center = Contact.ImpactPoint;
	B.Sparks = FMath::Clamp(Count,0,64);
	B.Seed = int32(GFrameCounter & 0xffff) * 31 + Bursts.Num();
	B.Push = (Defense ? Defense->PushDirection : Contact.AttackDirection).GetSafeNormal2D(
		UE_SMALL_NUMBER, Hero->GetActorForwardVector() * (Defense ? -1. : 1.));
	B.Normal = Contact.ImpactNormal.GetSafeNormal(UE_SMALL_NUMBER,-B.Push);
	B.Reflected = Contact.SlashDirection.GetSafeNormal(UE_SMALL_NUMBER,B.Push).MirrorByVector(B.Normal);
	B.Foot = Hero->GetActorLocation() - FVector::UpVector*(Hero->GetSimpleCollisionHalfHeight()-3.f);
	B.bGrounded = Defense && Hero->GetCharacterMovement()->IsMovingOnGround();
	B.bShatter = Defense && Defense->bShatter && IsValid(Contact.Attacker.Get());
	if (B.bShatter)
		B.ShatterAt = Contact.Attacker->GetActorLocation() + Contact.Attacker->GetActorForwardVector()*Contact.Attacker->GetSimpleCollisionRadius();
	DrawSurface(-1.f,-1.f);
	SetComponentTickEnabled(true);
}

void UGhostClashFeedbackComponent::PauseWindow()
{
	if (!Hero->IsLocallyControlled() || !Hero->IsPlayerControlled() || !Profile) return;
	const EGhostHitShape Shape = GhostClash::ActiveShape(*Combat);
	if (Shape == EGhostHitShape::Shot)
	{
		Play(Profile->GunCatch, Hero->GetActorLocation(), .31f);
		return;
	}
	bFistCue = Shape == EGhostHitShape::Fist;
	CueAt = GetWorld()->GetTimeSeconds();
	CueMove = Combat->CurrentMove();
	SetComponentTickEnabled(true);
}

void UGhostClashFeedbackComponent::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
	Super::TickComponent(Delta, Type, Tick);
	if (!IsValid(Combat) || !Profile)
	{
		ResetEffects();
		return;
	}
	const double Now = GetWorld()->GetTimeSeconds();
	const float ClashAge = SparksAt < 0. ? -1.f : float(GetWorld()->GetAudioTimeSeconds() - SparksAt);
	const float CueAge = CueAt < 0. ? -1.f : float(Now - CueAt);
	const bool bClash = ClashAge >= 0.f && ClashAge < (bShatter ? .46f : .32f);
	const bool bCue = CueAge >= 0.f && CueAge < Profile->PauseCueSeconds && Combat->CurrentMove() == CueMove;
	const double AudioNow = GetWorld()->GetAudioTimeSeconds();
	Bursts.RemoveAll([AudioNow](const FGuardBurst& B){ return AudioNow-B.Start >= .46; });
	if (!Bursts.IsEmpty() && Bursts.Last().bGrounded && Guard.IsValid() && Guard->IsHolding())
	{
		auto& B = Bursts.Last();
		B.bBraced |= Guard->IsBraced();
		B.Slide = FMath::Clamp(float((Hero->GetActorLocation()-B.Foot).Dot(B.Push)),0.f,75.f);
	}
	if (bClash || bCue || !Bursts.IsEmpty()) DrawSurface(bClash ? ClashAge : -1.f, bCue ? CueAge : -1.f);
	else
	{
		if (Surface) Surface->ClearAllMeshSections();
		SetComponentTickEnabled(false);
	}
}
