#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Combat/Data/GhostWarpSettings.h"
#include "Combat/Data/GhostReactionSettings.h"
#include "Combat/Data/GhostEffects.h"
#include "Combat/Data/GhostPerfectDodgeSettings.h"
#include "GhostMoveSetDataAsset.generated.h"

class UStaticMesh;
class UAnimSequence;
class UCameraRigAsset;
class UCameraShakeAsset;
class UCurveFloat;

UENUM(BlueprintType)
enum class EGhostCommand : uint8 { None, Light, Heavy, Dodge, Shoot, Launch };

UENUM(BlueprintType)
enum class EGhostTechnique : uint8 { Normal, Pause, ForwardForward, BackForward, Counter };

USTRUCT(BlueprintType)
struct GHOST_API FGhostCommandTiming
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, meta=(ClampMin="0", Units="s")) float DoubleTap = .28f;
	UPROPERTY(EditAnywhere, meta=(ClampMin="0", Units="s")) float Reverse = .32f;
	UPROPERTY(EditAnywhere, meta=(ClampMin="0", Units="s")) float ButtonGrace = .12f;
	UPROPERTY(EditAnywhere, meta=(ClampMin="0", ClampMax="1")) float Engage = .65f;
	UPROPERTY(EditAnywhere, meta=(ClampMin="0", ClampMax="1")) float Neutral = .25f;
};

/** Read from the move in flight, even when another weapon is preselected. */
USTRUCT(BlueprintType)
struct GHOST_API FGhostClashSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="0", ClampMax="180", Units="deg")) float HalfAngle = 60.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="0", Units="s")) float HitStop = .1f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="0", Units="s")) float CounterSeconds = .4f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="0", Units="s")) float StunSeconds = .55f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="0")) float PoiseDamage = 25.f;
};

USTRUCT(BlueprintType)
struct GHOST_API FGhostSkillEntry
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly) EGhostTechnique Technique = EGhostTechnique::ForwardForward;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) EGhostCommand Command = EGhostCommand::Light;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) bool bAir = false;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) FName Move;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) FName Alternate;
};

UENUM(BlueprintType)
enum class EGhostAction : uint8 { Strike, Launcher, Rise, AirStrike, DiveStart, DiveLoop, DiveLand, Dodge, Reaction, Charge, Shoot };

/** Automatic follows the attack type. Locked actions must finish first. */
UENUM(BlueprintType)
enum class EGhostGuardCancel : uint8 { Automatic, Immediate, AfterStrike, Locked };

UENUM(BlueprintType)
enum class EGhostAxeSlam : uint8 { None, Light, Heavy, Special };

UENUM(BlueprintType)
enum class EGhostHitShape : uint8 { Blade, Fist, Impact, Shot, Spell, OrbitBlade, Wave };

/** Incoming attack policy. A mixed attack can change policy between contacts. */
UENUM(BlueprintType)
enum class EGhostThreatType : uint8 { Normal, Blue, Red };

/** Orthogonal to red/blue defense. An accent ends a short, protected burst. */
UENUM(BlueprintType)
enum class EGhostCutRole : uint8 { Normal, Rapid, Accent, Finisher, HeavyFinisher, Wave, HeavyWave };

UENUM(BlueprintType)
enum class EGhostOrbitPath : uint8 { Send, Cross, Wheel, Split, Guard, Recall, Lift, Crush, Surge };

UENUM(BlueprintType)
enum class EGhostSpell : uint8 { Bolt, Blast, Nova, Gravity, Chain, Seed, Thorn, Harvest };

USTRUCT(BlueprintType)
struct GHOST_API FGhostWeaponPart
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly) TObjectPtr<UStaticMesh> Mesh;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) FName Bone = TEXT("hand_r");
	UPROPERTY(EditAnywhere, BlueprintReadOnly) FTransform Offset;
};

UENUM(BlueprintType)
enum class EGhostWoundAction : uint8 { None, Apply, Detonate };

/** Ballistic distances in cm. Negative height migrates pre-rebound windows, zero explicitly opts out. */
USTRUCT(BlueprintType)
struct GHOST_API FGhostReboundSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="-1", Units="cm")) float Height = -1.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="0", Units="cm")) float Distance = 0.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="0", Units="cm")) float ScatterDistance = 0.f;

	static FGhostReboundSettings DefaultFor(FName Move);
};

USTRUCT(BlueprintType)
struct GHOST_API FGhostHitWindow
{
	GENERATED_BODY()

	int32 Ignition = 0;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) int32 Start = 0;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) int32 End = 0;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) EGhostHitShape Shape = EGhostHitShape::Blade;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Combat) EGhostWoundAction Wound = EGhostWoundAction::None;
	UPROPERTY(EditAnywhere, Category=Orbit) EGhostOrbitPath Orbit = EGhostOrbitPath::Send;
	UPROPERTY(EditAnywhere, Category=Orbit) bool bGravityBurst = false;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) FName Bone = TEXT("hand_r");
	/** Nonzero impact origins are in cm from the attacker's feet, in facing space. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly) FVector OriginOffset = FVector::ZeroVector;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="1")) float Radius = 18;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="0")) float Damage = 15;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Spell) EGhostSpell Spell = EGhostSpell::Bolt;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Spell) float ProjectileSpeed = 1100.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Spell) float BlastRadius = 0.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Spell) bool bLowStagger = false;
	/** Negative uses the defender's standard damage-to-poise ratio. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly) float PoiseDamage = -1.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Clash) bool bCanClash = true;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Clash) bool bCanBeClashed = true;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Clash) EGhostThreatType Threat = EGhostThreatType::Normal;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Clash) EGhostCutRole Cut = EGhostCutRole::Normal;
	bool IsFlurryCut() const { return Cut == EGhostCutRole::Rapid || Cut == EGhostCutRole::Accent; }
	bool IsDecisive() const { return Cut == EGhostCutRole::Finisher || Cut == EGhostCutRole::HeavyFinisher; }
	bool IsSwordWave() const { return Cut == EGhostCutRole::Wave || Cut == EGhostCutRole::HeavyWave; }
	/** A perfect guard against this contact breaks a regular melee attacker's poise. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Clash) bool bMeleeFinisher = false;
	/** Guard posture spent on a regular block. -1 uses the defender's default cost. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Clash, meta=(ClampMin="-1")) float GuardCostOverride = -1.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Shot) TObjectPtr<USoundBase> ShotSound;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Shot) TObjectPtr<UMaterialInterface> TracerMaterial;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) float Stun = .42f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) float Knockback = 0;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) float LaunchSpeed = 0;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Reaction) FGhostReboundSettings Rebound;
	/** A close-range impact can earn the same pressure and break link as the blade. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly) bool bMeleeImpact = false;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) float HitStop = .04f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) TObjectPtr<UCameraShakeAsset> Shake;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) TObjectPtr<UCameraRigAsset> Modifier;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) float ShakeScale = .28f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) FGhostReactionSettings Reaction;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) TObjectPtr<UGhostImpactProfile> Impact;
	UPROPERTY(EditAnywhere, Category=Presentation) TObjectPtr<class UGhostCombatPresentationProfile> Presentation;
	UPROPERTY(EditAnywhere, Category=Presentation, meta=(ClampMin="0", ClampMax="2")) float PresentationScale = 1.f;
	UPROPERTY(EditAnywhere, Category=Presentation, meta=(ClampMin="-1", ClampMax="1")) float SwingSide = 0.f;
};

USTRUCT(BlueprintType)
struct GHOST_API FGhostBranch
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly) EGhostCommand Command = EGhostCommand::Light;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) FName Next;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) int32 Start = 0;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) int32 End = 0;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) bool bRequireHit = false;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) EGhostTechnique Technique = EGhostTechnique::Normal;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) int32 Priority = 0;
};

USTRUCT(BlueprintType)
struct GHOST_API FGhostMoveDefinition
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Action) FName ID;
	/** One-based position in the shared melee light chain. Zero for skills and other moves. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Action, meta=(ClampMax="6")) uint8 GroundBeat = 0;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Action) EGhostAction Action = EGhostAction::Strike;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Action) EGhostAxeSlam AxeSlam = EGhostAxeSlam::None;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Action) bool bAir = false;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Action) bool bUninterruptible = false;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Defense) EGhostGuardCancel GuardCancel = EGhostGuardCancel::Automatic;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Animation) TObjectPtr<UAnimSequence> Animation;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Animation) int32 StartFrame = 0;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Animation) int32 EndFrame = 30;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Animation, meta=(ClampMin="0.1")) float Rate = 1;
	/** Switch to Rate at this source frame, preserving authored contact and cancel keys. */
	UPROPERTY(EditAnywhere, Category=Animation) int32 SwingFrame = -1;
	UPROPERTY(EditAnywhere, Category=Animation, meta=(ClampMin="0.1")) float WindupRate = 1.f;
	float SecondsTo(float Key) const
	{
		const float Windup = SwingFrame > StartFrame ? FMath::Max(0.f, FMath::Min(Key, float(SwingFrame)) - StartFrame) : 0.f;
		return (Windup / WindupRate + (Key-StartFrame-Windup) / Rate) / FPS();
	}
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Animation) float BlendIn = .055f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Animation) float BlendOut = .11f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Weapon) int32 DrawFrame = -1;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Weapon) int32 SheatheFrame = -1;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Combat) TArray<FGhostHitWindow> Hits;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Combat, meta=(TitleProperty="Next")) TArray<FGhostBranch> Branches;
	/** Follow on held launcher hit, dive start completion or dive landing. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Combat) FName FollowUp;
	/** A charge released early takes this move instead of FollowUp. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Combat) FName TapMove;
	/** Absolute source frames. -1 opts out. */
	UPROPERTY(EditAnywhere, Category=Ignition) int32 BeatFrame = -1;
	UPROPERTY(EditAnywhere, Category=Ignition) int32 CommitFrame = -1;
	UPROPERTY(EditAnywhere, Category=Ignition) bool bSpendAll = false;
	UPROPERTY(EditAnywhere, Category=Ignition) FName PartialRelease;
	UPROPERTY(EditAnywhere, Category=Ignition) float WaveRange = 0;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Motion, meta=(ClampMin="0")) float ApproachGap = 31.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Combat) float BufferSeconds = .2f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Combat) int32 DodgeFrom = -1;
	/** First frame which can branch to a different weapon's entry move. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Combat) int32 LinkFrom = -1;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Combat) float InvulnerableSeconds = 0;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Motion) float Distance = 0;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Motion) float TravelSeconds = .18f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Motion, meta=(ClampMin="0")) float TravelDelay = 0;
	/** Backstep during TravelDelay, then advance along the committed attack direction. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Motion, meta=(ClampMin="0")) float RetreatDistance = 0;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Motion) TObjectPtr<UCurveFloat> StrengthCurve;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Motion) float VerticalSpeed = 0;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Motion) FGhostWarpSettings Warp;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Effects) FGhostSwingFX Effects;

	float FPS() const;
};

/** Nominal speed and normalized mid-stance of the left foot for one run loop. */
USTRUCT(BlueprintType)
struct GHOST_API FGhostRunStride
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="1")) float Speed = 425.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="0", ClampMax="1")) float LeftPlant = 0.f;
};

UCLASS(BlueprintType)
class GHOST_API UGhostMoveSetDataAsset : public UDataAsset
{
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Entry) FName GroundLight;
	/** Optional attacks for an explicit weapon change. Neither consumes a melee combo beat. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Entry) FName GroundSwap;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Entry) FName AirSwap;
	/** Natural landing follow-up, separate from a committed DiveLand. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Entry) FName LandingLight;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Entry) FName Launcher;
	UPROPERTY(EditAnywhere, Category=Defense) TObjectPtr<UAnimSequence> ParryPose;
	UPROPERTY(EditAnywhere, Category=Defense, meta=(ClampMin="0")) int32 ParryFrame = 0;
	UPROPERTY(EditAnywhere, Category=Entry) FName WaveCharge;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Entry) FName GroundFire;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Entry) FName AirFire;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Motion, meta=(ClampMin="0", Units="cm")) float PursuitLimit = 0.f;
	/** Negative disables melee run-in for ranged and anchored weapons. */
	UPROPERTY(EditAnywhere, Category=Motion, meta=(Units="cm")) float ChaseGap = -1.f;
#if WITH_EDITORONLY_DATA
	/** Migration marker, so a designer may subsequently disable pursuit or a specific slide. */
	UPROPERTY() bool bHasGroundReactions = false;
#endif
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Entry) FGhostCommandTiming CommandTiming;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Entry, meta=(TitleProperty="Move")) TArray<FGhostSkillEntry> Skills;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Entry) FName GroundHeavy;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Entry) FName AirLight;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Entry) FName AirHeavy;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Entry) FName GroundHit;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Entry) FName AirHit;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Combat) FGhostReactionSet Reactions;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Combat) FGhostPerfectDodgeSettings PerfectDodge;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Combat) FGhostClashSettings PerfectClash;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Effects) FGhostWeaponStyle Style;
	/** Clockwise from forward, in 45 degree steps. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Entry) TArray<FName> GroundDodges;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Entry) TArray<FName> AirDodges;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Weapon) FTransform Grip;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Weapon) FName DisplayName;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Weapon) bool bBriar = false;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Weapon) TArray<FGhostWeaponPart> Parts;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Weapon) TObjectPtr<class UGhostBladeTrajectoryProfile> OrbitProfile;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Locomotion) TObjectPtr<UAnimSequence> Idle;
	/** Optional eight-way loops, clockwise from forward. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Locomotion) TArray<TObjectPtr<UAnimSequence>> Walk;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Locomotion) TArray<TObjectPtr<UAnimSequence>> Run;
	/** Stride calibration for directional runs layered with the upright weapon carry. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Locomotion) TArray<FGhostRunStride> RunStrides;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Weapon) FVector BladeBase = FVector(0,0,5);
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Weapon) FVector BladeTip = FVector(0,0,103);
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Moves, meta=(TitleProperty="ID"))
	TArray<FGhostMoveDefinition> Moves;

	const FGhostMoveDefinition* Find(FName ID) const;
	const FGhostMoveDefinition* LightAt(uint8 Beat) const;
	const FGhostSkillEntry* FindSkill(EGhostTechnique Technique, EGhostCommand Command, bool bAir) const;
	bool CheckMoves(TArray<FText>& Errors) const;
#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif
};
