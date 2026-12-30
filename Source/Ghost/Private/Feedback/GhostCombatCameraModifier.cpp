#include "GhostCombatCameraModifier.h"

#include "Camera/PlayerCameraManager.h"
#include "Characters/GhostCharacter.h"
#include "Characters/GhostRivalCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostGuardComponent.h"
#include "Combat/GhostTargetingComponent.h"
#include "Engine/World.h"
#include "Feedback/GhostCombatAudioBus.h"
#include "Feedback/GhostCombatFeedbackComponent.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "Feedback/GhostGuardFeedbackProfile.h"
#include "GhostKillFeedback.h"
#include "Materials/MaterialInstanceDynamic.h"

void UGhostCombatCameraModifier::Attach(AGhostCharacter& Character)
{
	Hero = &Character;
	Combat = Character.FindComponentByClass<UGhostCombatComponent>();
	GuardState = Character.FindComponentByClass<UGhostGuardComponent>();
	Targeting = Character.FindComponentByClass<UGhostTargetingComponent>();
	if (GuardState.IsValid())
		GuardState->OnGuardImpact.AddUObject(this, &UGhostCombatCameraModifier::GuardImpact);
	if (Combat.IsValid())
	{
		Combat->OnResolvedHit.AddUObject(this, &UGhostCombatCameraModifier::Resolved);
		Combat->OnGunFired.AddUObject(this, &UGhostCombatCameraModifier::Fired);
	}
	auto* Base = GhostFeedback::Material(TEXT("M_GhostImpactFrame"));
	if (Base) Screen = UMaterialInstanceDynamic::Create(Base, this);
}

void UGhostCombatCameraModifier::Detach()
{
	if (GuardState.IsValid()) GuardState->OnGuardImpact.RemoveAll(this);
	if (Combat.IsValid())
	{
		Combat->OnResolvedHit.RemoveAll(this);
		Combat->OnGunFired.RemoveAll(this);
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
	MidKill = {};
	Shift = {};
	AirLock = {};
	bShiftDodge = false;
	Framing = Applied = {};
	Opponent.Reset();
	ShoulderDistance = 285.f;
	ShoulderFOV = 86.f;
	RevealAt = LastView = ShotAt = WoundAt = InkAt = BlurAt = -1.;
	GuardAt = DodgeAt = SwitchedAt = StormAt = BurstAt = TensionAt = -1.;
	VortexAt = -2.;
	ShotFrame = GunHitFrame = ContactFrame = MAX_uint64;
	ZoomKick = BlurPower = Mono = Blur = Dim = Tension = 0.f;
	if (Screen)
	{
		Screen->SetVectorParameterValue(TEXT("Effect"), FLinearColor::Black);
		Screen->SetVectorParameterValue(TEXT("ParryFX"), FLinearColor::Black);
	}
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
	if (Kind >= EBeat::Block) MidKill.Start = -1.;
	if (Kind >= EBeat::Parry)
		GuardAt = SwitchedAt = DodgeAt = StormAt = BurstAt = TensionAt = -1.;
	return true;
}

void UGhostCombatCameraModifier::SpecialPulse(float Degrees, float Seconds, float Peak)
{
	const bool bClash = Degrees < 0.f;
	if (!BeginBeat(bClash ? EBeat::Clash : EBeat::Dodge, Seconds, Peak)) return;
	Impact.Peak.Lens = Degrees;
	if (bClash) Impact.Peak.Travel.X = 17.;
}

void UGhostCombatCameraModifier::Deflect(const FGhostHitContext& Contact, bool bHeavy, float Side)
{
	if (!Hero.IsValid() || UGhostExecutionComponent::Occupied(Hero.Get()) ||
		(Impact.Kind == EBeat::Deflect && Age() < .05f) ||
		!BeginBeat(EBeat::Deflect, bHeavy ? .145f : .105f, .24f)) return;
	Opponent = Contact.Victim.Get();
	Impact.Peak.Travel = FVector(bHeavy ? -7. : -4., -Side * 2., 0.);
	Impact.Peak.Tilt = FRotator(.18, -.32 * Side, .53 * Side);
	Impact.Peak.Lens = bHeavy ? 1.4f : .8f;
	Impact.Frequency = bHeavy ? 58.f : 104.f;
	Impact.Shake = bHeavy ? .42f : .26f;
	Shake(EGhostShakeTier::Light, Impact.Shake);
}

void UGhostCombatCameraModifier::PerfectContact(FVector Point, float Degrees)
{
	// Non-breaking clashes and confirmed assists share a short rebound.
	if (!BeginBeat(EBeat::Clash, .2f, .24f)) return;
	if (auto* Audio = GetWorld()->GetSubsystem<UGhostCombatAudioBus>()) Audio->DuckAccent(1.f);
	GuardAt = GetWorld()->GetAudioTimeSeconds();
	GuardPoint = Point;
	InkAt = BlurAt = SwitchedAt = DodgeAt = -1.;
	Impact.Peak.Travel.X = 31.;
	Impact.Peak.Lens = -FMath::Min(8.f, Degrees*1.5f);
	Impact.bRebound = true;
	Impact.Shake = .74f;
	Impact.Frequency = 85.f;
	Shake(EGhostShakeTier::Heavy, Impact.Shake);
}

void UGhostCombatCameraModifier::Shake(EGhostShakeTier Tier, float Strength)
{
	if (Hero.IsValid())
		if (auto* Camera = Hero->FindComponentByClass<UGhostCombatFeedbackComponent>())
			Impact.bNativeShake = Camera->ShakeContact(Tier, Strength);
}

void UGhostCombatCameraModifier::CloseImpact(FVector Point, double Side)
{
	const bool bKill = Impact.Kind == EBeat::Kill;
	const bool bBroken = Impact.Kind == EBeat::GuardBreak;
	Focus = Point;
	Impact.Delay = 0.f;
	Impact.Crest = bKill ? .19f : .22f;
	Impact.Seconds = bKill ? .86f : .49f;
	Impact.Peak.Travel = FVector(bKill ? FinishTravel : 79., Side*11., bBroken ? -23. : -12.);
	Impact.Peak.Tilt = FRotator(bBroken ? -2.2 : 1.4, .65*Side, Side*(bKill ? 6.3 : 4.6));
	Impact.Peak.Lens = bKill ? FinishLens : -15.f;
	Impact.bRebound = false;
	Impact.Shake = FMath::Clamp(Impact.Shake, 1.f, 1.3f);
	Shake(bKill ? EGhostShakeTier::Execution : EGhostShakeTier::Break, Impact.Shake);
}

void UGhostCombatCameraModifier::BreakContact(FVector Point, AActor* Target)
{
	if (!Hero.IsValid() || !IsValid(CameraOwner) || UGhostExecutionComponent::Occupied(Hero.Get())) return;
	if (ContactFrame == GFrameCounter && Impact.Kind >= EBeat::GuardBreak) return;
	if (!BeginBeat(EBeat::Break, .49f, .22f)) return;
	ContactFrame = GFrameCounter;
	Opponent = Target;
	GuardPoint = Point;
	if (!Target) GuardAt = Impact.Start; // Clash or assist.
	else
	{
		InkAt = BlurAt = Impact.Start;
		Accent = FLinearColor(1.f, .19f, .022f);
		BlurPower = 1.f;
	}
	const double Y = CameraOwner->GetCameraRotation().UnrotateVector(Point - Hero->GetActorLocation()).Y;
	CloseImpact(Point, Y < 0. ? -1. : 1.);
}

void UGhostCombatCameraModifier::GuardImpact(const FGhostGuardResult& Result)
{
	if (!Hero.IsValid() || !IsValid(CameraOwner) || UGhostExecutionComponent::Occupied(Hero.Get())) return;
	if (Result.Outcome == EGhostGuardOutcome::None || Result.Outcome == EGhostGuardOutcome::Lethal) return;
	const bool bParry = Result.Outcome == EGhostGuardOutcome::Parry && !Result.bIntermediate;
	const bool bBroken = Result.Outcome == EGhostGuardOutcome::Break;
	const bool bHeavy = Result.IsHeavy();
	const auto& Cue = Result.Tuning;
	const EBeat Kind = Result.bShatter ? EBeat::Break : bParry ? EBeat::Parry : bBroken ? EBeat::GuardBreak : EBeat::Block;

	// Several attackers can contact the guard in one sample. Keep one impulse
	// from the strongest source, even if a stray projectile resolves last.
	if (Kind == Impact.Kind && Cue.Shake <= Impact.Shake &&
		(ContactFrame == GFrameCounter || (Kind == EBeat::Block && Age() < .065f))) return;
	const float Seconds = Result.bShatter ? .47f : FMath::Max(.1f, Cue.Seconds + (Kind == EBeat::Block ? .05f : 0.f));
	if (!BeginBeat(Kind, Seconds, bParry ? .13f : .21f)) return;
	ContactFrame = GFrameCounter;
	Opponent = Result.Contact.Attacker.Get();

	const FVector Direction = Result.Contact.SlashDirection.GetSafeNormal(UE_SMALL_NUMBER, Result.PushDirection);
	const double Across = CameraOwner->GetCameraRotation().UnrotateVector(Direction).Y;
	const double Side = FMath::Abs(Across) > .15 ? FMath::Sign(Across) : Result.bLeft ? 1. : -1.;
	Impact.bParry = bParry;
	Impact.bVertical = bHeavy || bBroken;
	Impact.Frequency = bBroken ? 65.f : bHeavy ? 43.f : 113.f;
	Impact.Shake = Cue.Shake;
	Impact.Peak.Lens = Cue.FOV;
	Impact.Peak.Travel = FVector(Cue.Travel, Side*(bHeavy ? 3.5 : 1.25), -Cue.Sink);
	Impact.Peak.Tilt = FRotator(bHeavy ? -.83 : -.22, .32*Side, (bHeavy ? -.93 : -.38)*Side);
	if (bParry)
	{
		GuardPoint = Result.Contact.ImpactPoint;
		// Two fighters on the view axis otherwise completely overlap as the
		// rival recoils. Choose the unobscured side once, never chase the blade.
		if (Opponent.IsValid() && Opponent->IsA<AGhostRivalCharacter>())
		{
			const FVector Axis = Opponent->GetActorLocation()-Hero->GetActorLocation();
			const FVector Local = CameraOwner->GetCameraRotation().UnrotateVector(Axis.GetSafeNormal2D());
			const float Overlap = 1.f-FMath::SmoothStep(.04f, .36f, float(FMath::Abs(Local.Y)));
			if (Local.X > .75 && Overlap > 0.f)
			{
				RevealAt = Impact.Start;
				RevealYaw = (Local.Y < -.08 ? 16.f : -16.f) * Overlap;
			}
		}
		InkAt = BlurAt = WoundAt = -1.;
		Impact.Peak.Travel.Y = Side*7.;
		Impact.Peak.Tilt = FRotator(bHeavy ? -1.2 : -.45, Side*.82, Side*2.);
	}
	else if (bBroken)
	{
		WoundAt = Impact.Start;
	}
	if (Result.bShatter || bBroken) CloseImpact(Result.Contact.ImpactPoint, bBroken ? -Side : Side);
	else Shake(bHeavy || bParry ? EGhostShakeTier::Heavy : EGhostShakeTier::Light, Impact.Shake);
}

void UGhostCombatCameraModifier::Dodge(FVector Origin)
{
	bShiftDodge = false;
	DodgePoint = Origin;
	DodgeAt = GetWorld()->GetAudioTimeSeconds();
}

void UGhostCombatCameraModifier::Transition(FVector Point, bool bParty)
{
	SwapPoint = Point;
	SwitchedAt = GetWorld()->GetAudioTimeSeconds();
	bHandoff = bParty;
}

void UGhostCombatCameraModifier::VoidTension(FVector Point, float Strength)
{
	if (GetWorld()->GetAudioTimeSeconds()-BurstAt < .45) return;
	TensionAt = GetWorld()->GetAudioTimeSeconds();
	Tension = FMath::Clamp(Strength,0.f,1.f);
	MagicCenter = Point;
}

void UGhostCombatCameraModifier::Release(FVector Point, bool bVoid)
{
	const double Now = GetWorld()->GetAudioTimeSeconds();
	if (Now == (bVoid ? BurstAt : StormAt) || !BeginBeat(bVoid ? EBeat::Void : EBeat::Storm, bVoid ? .43f : .32f, .22f)) return;
	if (bVoid) BurstAt = Now;
	else StormAt = Now;
	MagicCenter = Point;
	TensionAt = InkAt = BlurAt = GuardAt = DodgeAt = SwitchedAt = -1.;
	Impact.Peak.Lens = bVoid ? 8.f : 5.f;
	Impact.Peak.Travel.X = bVoid ? -49. : -27.;
	Impact.Peak.Tilt.Pitch = bVoid ? -.83 : 1.6;
	Impact.Shake = bVoid ? 1.15f : .84f;
	Impact.Frequency = 50.f;
	Impact.bVertical = true;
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
	if (!Hero.IsValid()) return;
	const auto& Cue = Hit.Cue;
	const auto& Contact = Hit.Contact;
	if (!Hit.bFirstInWindow && !Hit.bBrokePoise && !Hit.bKilled) return;
	if (UGhostExecutionComponent::Occupied(Hero.Get()))
	{
		if (Hit.bKilled && Contact.Attacker.Get() == Hero.Get())
			Shake(EGhostShakeTier::Execution, Cue.Shake * FMath::Sqrt(Cue.Strength));
		return;
	}
	const auto Kill = GhostFeedback::KillBeat(*Hero, Hit);
	if (Kill == GhostFeedback::EKillBeat::Invalid) return;
	const bool bMidKill = Kill == GhostFeedback::EKillBeat::MidFight;
	const bool bFinish = Kill == GhostFeedback::EKillBeat::Finish;
	const bool bMajor = Hit.bBrokePoise || bFinish;
	if (bMidKill || bFinish)
	{
		// Keep the first contact's focus and recoil when a later victim dies.
		// The cast serial belongs to this hit even after an assist or a swap.
		// Reflected bolts share a sentinel serial but have independent first hits.
		const bool bPush = bMidKill &&
			(Hit.bFirstInWindow || MidKill.Serial != Hit.AttackSerial || MidKill.Window != Contact.HitIndex) &&
			(Impact.Kind <= EBeat::Heavy || Age() >= Impact.Seconds);
		if (bPush)
			MidKill = { GetWorld()->GetAudioTimeSeconds(), Hit.AttackSerial, Contact.HitIndex };
#if !UE_BUILD_SHIPPING
		if (FParse::Param(FCommandLine::Get(), TEXT("GhostAudioLog")))
			UE_LOG(LogTemp, Display, TEXT("GHOST_KILL frame=%llu id=%s serial=%u window=%d victim=%s tier=%s push=%d strength=%.2f"),
				GFrameCounter, *Contact.MoveID.ToString(), Hit.AttackSerial, Contact.HitIndex, *GetNameSafe(Contact.Victim.Get()),
				bMidKill ? TEXT("mid") : TEXT("finish"), int32(bPush), bMidKill ? MidKillStrength : 1.f);
#endif
		if (bMidKill && !Hit.bFirstInWindow) return;
	}
	const bool bReceived = Contact.Victim.Get() == Hero.Get();
	if (!bMajor && !bReceived && (Contact.MoveID == TEXT("Orbit.Burst") || Contact.MoveID == TEXT("Mage.Storm"))) return;
	const bool bGun = Cue.Weapon == EGhostWeaponFeel::Gun;
	const bool bFist = Cue.Weapon == EGhostWeaponFeel::Fist;
	const bool bPower = Cue.bHeavy || Cue.bCharged || Cue.bCounter || Cue.bSlam || Cue.bLaunch;
	if (bGun && GunHitFrame == GFrameCounter && !bMajor) return;
	if (bGun) GunHitFrame = GFrameCounter;
	const EBeat Kind = bFinish ? EBeat::Kill : Hit.bBrokePoise ? EBeat::Break : bPower ? EBeat::Heavy : EBeat::Light;
	if (!Hit.bFirstInWindow && Impact.Kind >= Kind && Age() < Impact.Seconds) return;
	const double Now = GetWorld()->GetAudioTimeSeconds();
	if (Impact.Kind == EBeat::Parry && Cue.bCounter && !bReceived) Impact = {};
	if ((ContactFrame == GFrameCounter && Kind <= Impact.Kind) ||
		(Kind < EBeat::Break && Impact.Kind >= EBeat::Storm && Age() < Impact.Seconds)) return;
	ContactFrame = GFrameCounter;
	if (bReceived) WoundAt = Now;
	const float Duration = Kind >= EBeat::Break ? .47f : bPower ? .26f : bGun ? .125f : Cue.bRapid ? .109f : .17f;
	// Physical contact can occur while the previous clash lens is recovering.
	// The screen impulse belongs to the new hit, independent of lens priority.
	const bool bInk = Cue.SlowSeconds > 0.f || bMajor;
	if (bInk)
	{
		InkAt = Now;
		if (Cue.Weapon == EGhostWeaponFeel::Briar) Accent = Cue.Tint;
		else if (Cue.Weapon == EGhostWeaponFeel::Orbit) Accent = FLinearColor(.61f,.17f,1.f);
		else Accent = bFist || bReceived || Cue.Tint.R > Cue.Tint.B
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
	if (auto* Audio = GetWorld()->GetSubsystem<UGhostCombatAudioBus>())
		Audio->DuckAccent(Kind >= EBeat::Break ? 1.f : bPower ? .72f : .45f);
	Opponent = bReceived ? Contact.Attacker.Get() : bMidKill ? nullptr : Contact.Victim.Get();
	const float Power = FMath::Clamp(Cue.Strength, 0.f, 2.f);
	const float Side = Cue.Side != 0.f ? Cue.Side : (Hit.AttackSerial + Contact.HitIndex) % 2 ? -1.f : 1.f;
	FOffset& Peak = Impact.Peak;
	Peak.Lens = Cue.FOV;
	Impact.Shake = Cue.Shake;
	Impact.Frequency = bGun ? 124.f : (bFist || bReceived) ? 44.f : 94.f;
	if (Cue.bCounter) Impact.Crest = .105f;
	Impact.bVertical = Cue.bSlam || Cue.bLaunch;
	if (bMajor)
	{
		CloseImpact(Contact.ImpactPoint, Side);
		return;
	}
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
	if (!bReceived && Kind == EBeat::Light)
	{
		// A string of light attacks should read through travel and kick,
		// without pumping the focal length on every contact.
		Peak.Lens = 0.f;
		Peak.Travel.X *= .32;
		Impact.Shake *= .62f;
	}
	if (!bReceived && (Contact.MoveID == TEXT("Fist.Breaker") || Cue.bSlam ||
		Contact.MoveID == TEXT("Katana.Ground.Heavy")))
	{
		const bool bFire = Contact.MoveID == TEXT("Fist.Breaker");
		if (bFire) VortexAt = Now;
		Peak.Travel.X = bFire ? -36. : -33.;
		Peak.Tilt.Pitch = bFire ? 5.7 : -1.3;
		Peak.Lens = bFire ? 7.f : 5.f;
		Impact.Seconds = bFire ? .72f : .42f;
		Impact.Crest = .29f;
		Impact.bRebound = false;
	}
	Shake(bPower ? EGhostShakeTier::Heavy : EGhostShakeTier::Light, Impact.Shake);
}

FString UGhostCombatCameraModifier::Describe() const
{
	return FString::Printf(TEXT("Camera dFOV %+.2f travel %.1fcm roll %+.2f beat %d ink %.2f blur %.2f"),
		Applied.Lens, Applied.Travel.Size(), Applied.Tilt.Roll, int32(Impact.Kind), Mono, Blur);
}
