#include "Animation/GhostGuardReactionComponent.h"
#include "Animation/AnimSequence.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostGuardComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "Feedback/GhostGuardFeedbackProfile.h"
#include "GameFramework/Character.h"
#include "UObject/ConstructorHelpers.h"

UGhostGuardReactionComponent::UGhostGuardReactionComponent()
{
	static ConstructorHelpers::FObjectFinder<UAnimSequence> Hit(TEXT("/Game/Katana/Animations/08_Hit/08_Block/AS_Block_Hit_Seq"));
	static ConstructorHelpers::FObjectFinder<UAnimSequence> Broken(TEXT("/Game/Katana/Animations/08_Hit/08_Block/AS_Block_Hit_Break_Seq"));
	static ConstructorHelpers::FObjectFinder<UAnimSequence> Side(TEXT("/Game/AnimationPacks/MartialArtsFightGame/Animations/Volume2/Side_Block_Break"));
	static ConstructorHelpers::FObjectFinder<UAnimSequence> Frank(TEXT("/Game/AnimationPacks/Frank_RPG_2Handed/Animations/Frank_RPG_2Hand_Block_in_Place"));
	BladeHit = Hit.Object;
	BladeBreak = Broken.Object;
	FistBreak = Side.Object;
	AxeBlock = Frank.Object;
}

void UGhostGuardReactionComponent::BeginPlay()
{
	Super::BeginPlay();
	Guard = GetOwner()->FindComponentByClass<UGhostGuardComponent>();
	Combat = GetOwner()->FindComponentByClass<UGhostCombatComponent>();
	if (Guard) Guard->OnGuardImpact.AddUObject(this, &UGhostGuardReactionComponent::OnImpact);
	if (Combat) Combat->OnReceivedHit.AddDynamic(this, &UGhostGuardReactionComponent::OnHit);
}

void UGhostGuardReactionComponent::EndPlay(EEndPlayReason::Type Reason)
{
	if (Guard) Guard->OnGuardImpact.RemoveAll(this);
	if (Combat) Combat->OnReceivedHit.RemoveDynamic(this, &UGhostGuardReactionComponent::OnHit);
	Duration = 0.f;
	Super::EndPlay(Reason);
}

void UGhostGuardReactionComponent::OnHit(AActor* Attacker, float Damage)
{
	// A real hit can interrupt a break before posture recovers.
	Duration = 0.f;
}

void UGhostGuardReactionComponent::OnImpact(const FGhostGuardResult& Result)
{
	Duration = 0.f;
	bParry = Result.Outcome == EGhostGuardOutcome::Parry;
	if (!bParry && Result.Outcome != EGhostGuardOutcome::Block && Result.Outcome != EGhostGuardOutcome::Break) return;
	bBreak = Result.Outcome == EGhostGuardOutcome::Break;
	Serial = Guard->StanceSerial();
	Start = GetWorld()->GetAudioTimeSeconds();
	Duration = bBreak ? FMath::Min(1.f, Guard->BreakSeconds) : Result.Tuning.Motion.Recovery;
	Pose = {};
	Pose.Away = Result.PushDirection.GetSafeNormal2D(UE_SMALL_NUMBER, -GetOwner()->GetActorForwardVector());
	const float Power = Result.Tuning.PoseStrength * (bBreak ? 1.4f : FMath::GetMappedRangeValueClamped(
		FVector2f(9.f, 60.f), FVector2f(.70f, 1.36f), Result.Tuning.Motion.Slide));
	Pose.Lean = (bParry ? -15.f : 12.f) * Power;
	Pose.Twist = (Result.bLeft ? -7.f : 7.f) * Power;
	Pose.Drop = (bBreak || Result.IsHeavy() ? 9.f : 6.f) * Power;
	Pose.Step = (bBreak || Result.IsHeavy() ? 16.f : 7.f) * Power;
	Pose.bPlantRearFoot = !bBreak;
	if (!bBreak)
	{
		Pose.Drop *= bParry ? 1.55f : 1.18f;
		Pose.Step *= Result.IsHeavy() ? 1.15f : 1.55f;
		Pose.Twist *= 1.25f;
	}

	using Grip = EGhostGuardStyle;
	switch (Result.Style)
	{
	case Grip::Katana:
	case Grip::Ember:
		Pose.Clip = bBreak ? BladeBreak.Get() : BladeHit.Get();
		Pose.ClipWeight = bBreak ? 1.f : .24f + .52f * Power;
		break;
	case Grip::Axe:
		// Keep both hands on Frank's shaft. The entire upper body takes the blow.
		Pose.Clip = AxeBlock.Get();
		Pose.ClipWeight = .95f;
		Pose.Drop *= 1.18f;
		break;
	case Grip::Fist:
		if (bBreak)
		{
			Pose.Clip = FistBreak.Get();
			Pose.ClipWeight = 1.f;
		}
		else
		{
			Pose.Arm = 16.f * Power;
			Pose.Lean = -FMath::Abs(Pose.Lean) * .85f;
		}
		break;
	default:
		// Preserve the mage's individual guard grips. Absorb through wrist and elbows.
		Pose.Arm = (bBreak ? -17.f : Result.Style == Grip::Briar ? 13.f : 8.f) * Power;
		Pose.Wrist = (Result.Style == Grip::Staff ? 6.f : 9.f) * Power;
		if (Result.Style == Grip::Orbit) Pose.Twist *= 1.7f;
		break;
	}
}

bool UGhostGuardReactionComponent::Sample(FGhostGuardPose& Out)
{
	if (!Guard || !Combat) return false;
	Out = {};
	const bool bImpact = SampleImpact(Out);
	if ((!Guard->IsHolding() && !bImpact) || Combat->IsBusy()) return bImpact;
	const auto* Set = Combat->SelectedSet();
	// Some directional block clips carry the blade low during a turn. Keep
	// their footwork and shoulder rhythm under the raised weapon pose.
	if (!Set) return bImpact;
	if (!Set->ParryPose && Set->bBriar) Set = Combat->MoveSet.Get();
	if (!Set || !Set->ParryPose) return bImpact;
	const double Now = GetWorld()->GetAudioTimeSeconds();
	if (RaisedSerial != Guard->StanceSerial())
	{
		RaisedSerial = Guard->StanceSerial();
		RaisedAt = Now;
	}
	Out.Stance = Set->ParryPose.Get();
	Out.StanceTime = Set->ParryFrame / Out.Stance->GetSamplingFrameRate().AsDecimal();
	const float Weight = Set->GroundLight == TEXT("Katana.Ground.Light01") ? .86f : 1.f;
	Out.StanceWeight = bImpact ? 1.f : Weight * FMath::SmoothStep(0.f, .065f, float(Now - RaisedAt));
	return true;
}

bool UGhostGuardReactionComponent::SampleImpact(FGhostGuardPose& Out)
{
	if (Duration <= 0.f) return false;
	const float T = bBreak ? float((GetWorld()->GetAudioTimeSeconds() - Start) / Duration) : Guard->ResistancePhase();
	auto* Owner = GetOwner<ACharacter>();
	if (T < 0.f || T >= 1.f || !Owner || !Owner->GetMesh() ||
		(bBreak ? (!Guard->IsBroken() || Serial != Guard->StanceSerial()) :
			Combat->IsBusy() && !(Combat->IsFrozen() && bParry)))
	{
		Duration = 0.f;
		return false;
	}
	Out = Pose;
	Out.Away = Owner->GetMesh()->GetComponentQuat().UnrotateVector(Pose.Away);
	const float Pulse = bBreak ? FMath::Min(1.f, T * 10.f) * (1.f - FMath::SmoothStep(.15f,.68f,T))
		: (.76f + .24f * FMath::SmoothStep(0.f,.14f,T)) * (1.f - FMath::SmoothStep(.45f,1.f,T));
	const float Brace = Guard->IsBraced() ? 1.3f : 1.f;
	Out.Lean *= Pulse * Brace;
	Out.Twist *= Pulse;
	Out.Arm *= Pulse * Brace;
	Out.Wrist *= Pulse;
	Out.StepPhase = bBreak ? FMath::Min(1.f, T * 2.8f) : T;
	Out.Drop *= FMath::Sin(PI * Out.StepPhase);
	if (!bBreak && !bParry)
	{
		// Yield at the knees on contact, then rise once the rear foot takes the load.
		Out.Drop = Pose.Drop * (.42f + .58f * FMath::SmoothStep(0.f,.24f,T)) *
			(1.f - FMath::SmoothStep(.44f,1.f,T));
	}
	if (bParry)
	{
		// Settle into the frozen contact, then peel the weapon away after the rear foot lands.
		const float Open = FMath::SmoothStep(.30f,.60f,T) * (1.f-FMath::SmoothStep(.60f,1.f,T));
		Out.Drop = Pose.Drop * (1.f-FMath::SmoothStep(.30f,.86f,T));
		Out.Lean = Pose.Lean * (Brace * (1.f-FMath::SmoothStep(.22f,.56f,T)) - .42f * Open);
		Out.Twist = Pose.Twist * (Pulse - 2.3f * Open);
		Out.Arm -= 7.f * Open;
	}
	if (Guard->IsBraced()) Out.Step *= .45f;
	if (Pose.Clip)
	{
		// Sample only the impact portion of a regular block. Breaks use the full clip.
		const float Length = Pose.Clip->GetPlayLength();
		const bool bAxe = Pose.Clip == AxeBlock.Get();
		Out.ClipTime = bBreak && !bAxe ? Length * T :
			FMath::Min(Length, bAxe ? (.167f + .22f * T) : (.045f + .29f * T));
		Out.ClipWeight *= bBreak ? FMath::SmoothStep(0.f,.065f,T) * (1.f - FMath::SmoothStep(.8f,1.f,T)) : Pulse;
	}
	return true;
}
