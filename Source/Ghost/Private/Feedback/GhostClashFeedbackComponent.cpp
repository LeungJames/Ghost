#include "Feedback/GhostClashFeedbackComponent.h"

#include "Characters/GhostCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostPoiseComponent.h"
#include "Components/AudioComponent.h"
#include "Core/CameraShakeAsset.h"
#include "Engine/World.h"
#include "Feedback/GhostClashProfile.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "Feedback/GhostCombatFeedbackComponent.h"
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
	Combat->OnResolvedHit.AddUObject(this, &UGhostClashFeedbackComponent::ContactRumble);
	Combat->OnGunFired.AddUObject(this, &UGhostClashFeedbackComponent::FireRumble);
	Combat->OnPerfectClash.AddUniqueDynamic(this, &UGhostClashFeedbackComponent::PerfectClash);
	Combat->OnPauseWindow.AddUniqueDynamic(this, &UGhostClashFeedbackComponent::PauseWindow);
	Combat->OnCombatReset.AddUniqueDynamic(this, &UGhostClashFeedbackComponent::ResetEffects);
	Hero->ReceiveControllerChangedDelegate.AddUniqueDynamic(this, &UGhostClashFeedbackComponent::ControllerChanged);
}

void UGhostClashFeedbackComponent::EndPlay(EEndPlayReason::Type Reason)
{
	if (IsValid(Combat))
	{
		Combat->OnResolvedHit.RemoveAll(this);
		Combat->OnGunFired.RemoveAll(this);
		Combat->OnPerfectClash.RemoveDynamic(this, &UGhostClashFeedbackComponent::PerfectClash);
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
	ClashAt = CueAt = -1.;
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
	Sounds.RemoveAll([](const auto& Item){ return !Item.IsValid(); });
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
	// Reuse the impact, ripple and rumble without broadcasting a manual clash or granting a counter.
	PerfectClash(Contact);
	bAssist = true;
}

void UGhostClashFeedbackComponent::PerfectClash(const FGhostHitContext& Contact)
{
	bAssist = false;
	auto* Player = Cast<APlayerController>(Hero->GetController());
	if (!Player || !Player->IsLocalPlayerController() || !Profile) return;
	ClashAt = GetWorld()->GetTimeSeconds();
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
		Camera->PulseFOV(-Profile->ZoomDegrees * 1.4f, Profile->ZoomSeconds, .24f);
		Camera->PlayImpact(Profile->Shake, nullptr, Profile->ShakeScale * (bFistClash ? 1.35f : 1.f));
	}
	Rumble(FMath::Max(.86f, Profile->FistRumble), .10f, true, 0.f);
	OnRipple.Broadcast(Center, Profile->RippleRadius, Profile->RippleSeconds);
	// The resolver can fire after this frame's component ticks.
	DrawSurface(0.f, -1.f);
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

float UGhostClashFeedbackComponent::LabelOpacity() const
{
	if (bAssist || ClashAt < 0. || !Profile || Profile->LabelSeconds <= 0.f || !IsValid(Combat) || Combat->IsStunned()) return 0.f;
	const float Age = float(GetWorld()->GetTimeSeconds() - ClashAt);
	return 1.f - FMath::SmoothStep(.74f, 1.f, Age / Profile->LabelSeconds);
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
	const float ClashAge = ClashAt < 0. ? -1.f : float(Now - ClashAt);
	const float CueAge = CueAt < 0. ? -1.f : float(Now - CueAt);
	const bool bClash = ClashAge >= 0.f && ClashAge < (bShatter ? .46f : .32f);
	const bool bCue = CueAge >= 0.f && CueAge < Profile->PauseCueSeconds && Combat->CurrentMove() == CueMove;
	if (bClash || bCue) DrawSurface(bClash ? ClashAge : -1.f, bCue ? CueAge : -1.f);
	else
	{
		if (Surface) Surface->ClearAllMeshSections();
		SetComponentTickEnabled(false);
	}
}
