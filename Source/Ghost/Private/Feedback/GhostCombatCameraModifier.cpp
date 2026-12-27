#include "GhostCombatCameraModifier.h"

#include "Camera/PlayerCameraManager.h"
#include "Characters/GhostCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostPoiseComponent.h"
#include "Combat/GhostTargetingComponent.h"
#include "Engine/World.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "Materials/MaterialInstanceDynamic.h"

void UGhostCombatCameraModifier::Attach(AGhostCharacter& Character)
{
	Hero = &Character;
	Combat = Character.FindComponentByClass<UGhostCombatComponent>();
	Targeting = Character.FindComponentByClass<UGhostTargetingComponent>();
	if (Combat.IsValid())
	{
		Combat->OnResolvedHit.AddUObject(this, &UGhostCombatCameraModifier::Resolved);
		Combat->OnGunFired.AddUObject(this, &UGhostCombatCameraModifier::Fired);
		Combat->OnPerfectClash.AddUniqueDynamic(this, &UGhostCombatCameraModifier::Clashed);
	}
	auto* Base = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Combat/FX/Materials/M_GhostImpactFrame.M_GhostImpactFrame"));
	if (Base) Screen = UMaterialInstanceDynamic::Create(Base, this);
}

void UGhostCombatCameraModifier::Detach()
{
	if (Combat.IsValid())
	{
		Combat->OnResolvedHit.RemoveAll(this);
		Combat->OnGunFired.RemoveAll(this);
		Combat->OnPerfectClash.RemoveDynamic(this, &UGhostCombatCameraModifier::Clashed);
	}
	if (IsValid(CameraOwner))
	{
		CameraOwner->RemoveCameraModifier(this);
		AddedToCamera(nullptr);
	}
}

void UGhostCombatCameraModifier::ResetPresentation()
{
	Impact = {};
	Framing = Applied = {};
	Opponent.Reset();
	LastView = ShotAt = WoundAt = InkAt = BlurAt = -1.;
	ShotFrame = GunHitFrame = MAX_uint64;
	ZoomKick = BlurPower = Mono = Blur = 0.f;
	if (Screen) Screen->SetVectorParameterValue(TEXT("Effect"), FLinearColor::Black);
}

float UGhostCombatCameraModifier::Age() const
{
	// Dodge retains the original game-time curve. Short impact frames and gun
	// recoil use undilated seconds and still stop advancing when paused.
	const double Now = Impact.Kind == EBeat::Dodge ? GetWorld()->GetTimeSeconds() : GetWorld()->GetAudioTimeSeconds();
	return float(Now - Impact.Start);
}

bool UGhostCombatCameraModifier::BeginBeat(EBeat Kind, float Duration, float Crest)
{
	if (Duration <= 0.f || (Impact.Kind > Kind && Age() < Impact.Seconds)) return false;
	Impact = {};
	Impact.Kind = Kind;
	Impact.Start = Kind == EBeat::Dodge ? GetWorld()->GetTimeSeconds() : GetWorld()->GetAudioTimeSeconds();
	Impact.Seconds = Duration;
	Impact.Crest = FMath::Clamp(Crest, .01f, .99f);
	return true;
}

void UGhostCombatCameraModifier::SpecialPulse(float Degrees, float Seconds, float Peak)
{
	const bool bClash = Degrees < 0.f;
	if (!BeginBeat(bClash ? EBeat::Clash : EBeat::Dodge, Seconds, Peak)) return;
	Impact.Peak.Lens = Degrees;
	if (bClash) Impact.Peak.Travel.X = 17.;
}

void UGhostCombatCameraModifier::Clashed(const FGhostHitContext& Contact)
{
	// A clash costs poise without dealing damage. No resolved hit is expected.
	auto* Enemy = Contact.Attacker.Get();
	auto* Poise = IsValid(Enemy) ? Enemy->FindComponentByClass<UGhostPoiseComponent>() : nullptr;
	if (!Poise || !Poise->IsBroken()) return;
	FGhostResolvedHit Break;
	Break.Contact = Contact;
	Break.Contact.Attacker = Hero.Get();
	Break.Contact.Victim = Enemy;
	Break.bBrokePoise = true;
	const auto* Set = Combat.IsValid() ? Combat->CurrentSet() : nullptr;
	const auto* Move = Set ? Set->Find(Combat->CurrentMove()) : nullptr;
	Break.Cue.Weapon = Move && !Move->Hits.IsEmpty() && Move->Hits[0].Shape == EGhostHitShape::Fist
		? EGhostWeaponFeel::Fist : EGhostWeaponFeel::Katana;
	Break.Cue.Shake = 1.f;
	Resolved(Break);
}

void UGhostCombatCameraModifier::Fired(FName Bone, bool bVolley)
{
	if (ShotFrame == GFrameCounter)
	{
		if (bVolley) { ZoomKick = 1.5f; ShotSide = 0.f; }
		return;
	}
	ShotFrame = GFrameCounter;
	ShotAt = GetWorld()->GetAudioTimeSeconds();
	ShotSide = bVolley ? 0.f : Bone == TEXT("hand_l") ? -1.f : 1.f;
	ZoomKick = bVolley ? 1.5f : .4f;
}

void UGhostCombatCameraModifier::Resolved(const FGhostResolvedHit& Hit)
{
	if (!Hero.IsValid() || (!Hit.bFirstInWindow && !Hit.bBrokePoise && !Hit.bKilled)) return;
	const auto& Cue = Hit.Cue;
	const auto& Contact = Hit.Contact;
	const bool bReceived = Contact.Victim.Get() == Hero.Get();
	const bool bGun = Cue.Weapon == EGhostWeaponFeel::Gun;
	const bool bFist = Cue.Weapon == EGhostWeaponFeel::Fist;
	const bool bPower = Cue.bHeavy || Cue.bCharged || Cue.bCounter || Cue.bSlam || Cue.bLaunch;
	if (bGun && GunHitFrame == GFrameCounter && !Hit.bBrokePoise && !Hit.bKilled) return;
	if (bGun) GunHitFrame = GFrameCounter;
	const EBeat Kind = Hit.bKilled ? EBeat::Kill : Hit.bBrokePoise ? EBeat::Break : bPower ? EBeat::Heavy : EBeat::Light;
	const double Now = GetWorld()->GetAudioTimeSeconds();
	if (bReceived) WoundAt = Now;
	const float Duration = Kind >= EBeat::Break ? .47f : bPower ? .26f : bGun ? .125f : Cue.bRapid ? .109f : .17f;
	// Physical contact can occur while the previous clash lens is recovering.
	// The screen impulse belongs to the new hit, independent of lens priority.
	const bool bInk = Cue.SlowSeconds > 0.f || Hit.bBrokePoise;
	if (bInk && (Hit.bFirstInWindow || Hit.bBrokePoise))
	{
		InkAt = Now;
		Accent = Cue.Weapon == EGhostWeaponFeel::Orbit ? FLinearColor(.61f,.17f,1.f) : bFist || bReceived || Cue.Tint.R > Cue.Tint.B
			? FLinearColor(1.f,.055f,.032f) : FLinearColor(.08f,.72f,1.f);
	}
	if (bInk || (bPower && !bGun))
	{
		BlurAt = Now;
		BlurPower = bInk ? 1.f : .36f;
	}
	if (bInk || Now - InkAt > .20) Focus = Contact.ImpactPoint;
#if !UE_BUILD_SHIPPING
	if (FParse::Param(FCommandLine::Get(), TEXT("GhostAudioLog")))
		UE_LOG(LogTemp,Display,TEXT("GHOST_IMPACT frame=%llu id=%s window=%d ink=%d break=%d"),
			GFrameCounter,*Contact.MoveID.ToString(),Contact.HitIndex,int32(bInk),int32(Hit.bBrokePoise));
#endif
	if (!BeginBeat(Kind, Duration, Kind >= EBeat::Break ? .115f : .20f)) return;
	Opponent = bReceived ? Contact.Attacker.Get() : Contact.Victim.Get();
	const float Power = FMath::Clamp(Cue.Strength, 0.f, 2.f);
	const float Side = Cue.Side != 0.f ? Cue.Side : (Hit.AttackSerial + Contact.HitIndex) % 2 ? -1.f : 1.f;
	FOffset& Peak = Impact.Peak;
	Peak.Lens = Cue.FOV;
	Impact.Shake = Cue.Shake;
	Impact.Frequency = bGun ? 124.f : (bFist || bReceived) ? 44.f : 94.f;
	if (Cue.bCounter) Impact.Crest = .105f;
	Impact.bVertical = Cue.bSlam || Cue.bLaunch;
	if (bReceived)
	{
		const FVector Direction = Contact.SlashDirection.GetSafeNormal(UE_SMALL_NUMBER, Contact.AttackDirection);
		const FVector Local = CameraOwner->GetCameraRotation().UnrotateVector(Direction);
		Peak.Travel = Local * (bPower ? 27.f : 14.f);
		Peak.Tilt = FRotator(1.65 * Local.Z, 2.2 * Local.Y, -1.55 * Local.Y);
	}
	else if (bGun)
	{
		// A hitscan hit arrives in the same tick as its muzzle kick. Offset the
		// inward pulse so it cannot cancel the outward kick on the first frame.
		if (Kind < EBeat::Break) Impact.Delay = .033f;
		Peak.Travel.X = bPower ? 7. : 2.;
		Peak.Tilt.Pitch = bPower ? .36 : .12;
	}
	else if (Cue.Weapon == EGhostWeaponFeel::Orbit)
	{
		const bool bReturn = Cue.Stop >= .06f || bPower;
		const double Sweep = CameraOwner->GetCameraRotation().UnrotateVector(Contact.SlashDirection).Y;
		Peak.Travel = FVector(bPower ? 31. : bReturn ? 19. : -4., Sweep * (bReturn ? 12. : 6.), bPower ? -5. : 0.);
		Peak.Tilt = FRotator(bReturn ? -.82 : .28, Sweep*.86, Sweep*(bReturn ? 1.32 : .63));
		Impact.Frequency = bReturn ? 58.f : 112.f;
		Impact.bRebound = bReturn;
	}
	else if (bFist)
	{
		Peak.Travel = FVector(Cue.bCharged ? 39 : bPower ? 24 : 10, Side*(bPower ? 12 : 7), 0);
		Peak.Tilt = FRotator(bPower ? -1.1 : -.35, Side*1.3, -Side*.9);
		Impact.bRebound = true;
	}
	else
	{
		Peak.Travel = FVector(bPower ? 26 : 5, Side*(bPower ? 11 : 7), 0);
		Peak.Tilt = FRotator(bPower ? -.9 : 0, Side*.72, Side*(bPower ? 1.6 : .45));
	}
	if (Cue.bSlam)
	{
		Peak.Travel.Z -= 22;
		Peak.Tilt.Pitch = -2.25;
	}
	if (Cue.bLaunch && !bReceived)
	{
		Peak.Travel.Z = -20;
		Peak.Tilt.Pitch = 3.4;
	}
	Peak.Travel *= Power;
	Peak.Tilt *= Power;
	if (Kind >= EBeat::Break && !bReceived)
	{
		Peak.Lens = FMath::Min(-7.f, Peak.Lens);
		Peak.Travel.X = FMath::Max(33., Peak.Travel.X);
		Impact.Shake = FMath::Max(1.f, Impact.Shake);
	}
}

FString UGhostCombatCameraModifier::Describe() const
{
	return FString::Printf(TEXT("Camera dFOV %+.2f travel %.1fcm roll %+.2f beat %d ink %.2f blur %.2f"),
		Applied.Lens, Applied.Travel.Size(), Applied.Tilt.Roll, int32(Impact.Kind), Mono, Blur);
}
