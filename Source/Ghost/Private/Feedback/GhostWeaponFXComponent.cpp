#include "Feedback/GhostWeaponFXComponent.h"
#include "Feedback/GhostBoneImpactComponent.h"
#include "GhostWeaponVisuals.h"
#include "Characters/GhostBossCharacter.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/App.h"
#include "Materials/MaterialInterface.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/Data/GhostPerfectDodgeSettings.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "NiagaraSystem.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "ProceduralMeshComponent.h"
#include "Sound/SoundBase.h"
#include "Components/AudioComponent.h"

UGhostWeaponFXComponent::UGhostWeaponFXComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	Poses.SetNum(PerfectEchoSlot + 1);
	PoseMaterials.SetNum(PerfectEchoSlot + 1);
}

void UGhostWeaponFXComponent::BeginPlay()
{
	Super::BeginPlay();
	OwnerCharacter = CastChecked<ACharacter>(GetOwner());
	Combat = GetOwner()->FindComponentByClass<UGhostCombatComponent>();
	if (OwnerCharacter->GetNetMode() != NM_DedicatedServer && FApp::CanEverRender())
		Visuals = MakeShared<GhostWeaponVisuals::FState>();
}

void UGhostWeaponFXComponent::Play(USoundBase* Sound, float Volume, float Pitch, const FVector* At)
{
	if (!Sound || Volume <= 0.f || GetOwner()->GetNetMode() == NM_DedicatedServer) return;
	Voices.RemoveAll([](const auto& Voice){ return !Voice.IsValid() || !Voice->IsPlaying(); });
	if (Voices.Num() >= 12)
	{
		Voices[0]->Stop();
		Voices.RemoveAt(0, 1, EAllowShrinking::No);
	}
	const FVector Origin = At ? *At : GetOwner()->GetActorLocation();
	if (auto* Voice = UGameplayStatics::SpawnSoundAtLocation(this, Sound, Origin, FRotator::ZeroRotator, Volume, Pitch))
		Voices.Add(Voice);
#if !UE_BUILD_SHIPPING
	if (FParse::Param(FCommandLine::Get(), TEXT("GhostAudioLog")))
		UE_LOG(LogTemp, Display, TEXT("GHOST_SFX frame=%llu id=%s volume=%.3f pitch=%.3f"),
			GFrameCounter, *Sound->GetName(), Volume, Pitch);
#endif
}

void UGhostWeaponFXComponent::Draw(bool bDraw)
{
	if (Combat && Combat->CurrentSet())
		Play(bDraw ? Combat->CurrentSet()->Style.Draw : Combat->CurrentSet()->Style.Sheathe, bDraw ? .52f : .32f);
	if (Visuals) ++Visuals->Stroke;
}

void UGhostWeaponFXComponent::AirChanged(bool bAir)
{
	if (Combat && Combat->CurrentSet()) Play(bAir ? Combat->CurrentSet()->Style.Jump : Combat->CurrentSet()->Style.Land, .75f);
}

void UGhostWeaponFXComponent::Start(const FGhostMoveDefinition& Move, float Travel, const FGhostPerfectDodgeSettings* Perfect)
{
	Swing = Move.Effects;
	bSwingSound = Perfect != nullptr;
	const auto* Cue = Move.Hits.IsEmpty() || !Move.Hits[0].Presentation ? nullptr : &Move.Hits[0].Presentation->Cue;
	EchoTint = Cue ? GhostWeaponVisuals::Hue(Cue->Weapon) : Combat->CurrentSet()->Style.Tint;
	bEcho = !Perfect && (Swing.bEcho || Travel > Combat->CurrentSet()->Style.EchoThreshold || (Cue && Cue->bCounter));
	if (Visuals)
	{
		Visuals->EndStroke();
		Visuals->bSliding = !Move.bAir && (FMath::Abs(Travel) > 55.f || Move.RetreatDistance > 0.f ||
			Move.Action == EGhostAction::Dodge || Move.Action == EGhostAction::Reaction);
		Visuals->LastFeet = OwnerCharacter->GetActorLocation() -
			FVector::UpVector * (OwnerCharacter->GetSimpleCollisionHalfHeight() - 2.f);
		Visuals->bPlanted = true;
	}
	EchoCount = 0;
	EchoCooldown = 0;
	if (Perfect)
	{
		ResetPerfectDodge();
		Play(Swing.Sound, 1.f, Swing.Pitch * .72f);
		PerfectEchoAt = GetWorld()->GetTimeSeconds() + FMath::Max(0.f, Perfect->EchoDelay);
		PerfectEchoLifetime = Perfect->EchoLifetime;
	}
	if (bEcho) SpawnEcho();
}

void UGhostWeaponFXComponent::EndSwing()
{
	if (Visuals) Visuals->EndStroke();
	bEcho = false;
}

void UGhostWeaponFXComponent::Sample(const FGhostMoveDefinition& Move, float From, float To, bool Drawn)
{
	using namespace GhostWeaponVisuals;
	if (!bSwingSound && Swing.Sound && To >= Swing.SoundFrame)
	{
		Play(Swing.Sound, .85f, Swing.Pitch);
		bSwingSound = true;
	}
	if (!Visuals || !Combat || !Combat->CurrentSet()) return;
	auto& V = *Visuals;
	const auto& Set = *Combat->CurrentSet();
	auto* Mesh = OwnerCharacter->GetMesh();
	const auto* Boss = Cast<AGhostBossCharacter>(OwnerCharacter);
	const FVector Forward = OwnerCharacter->GetActorForwardVector();
	const FVector Right = OwnerCharacter->GetActorRightVector();
	const FVector Center = OwnerCharacter->GetActorLocation();
	V.bPhaseTwo = Boss && Boss->IsSecondPhase();
	if (Move.Action == EGhostAction::Charge)
	{
		const auto* Release = Set.Find(Move.FollowUp);
		if (Release && !Release->Hits.IsEmpty() && Release->Hits[0].Shape == EGhostHitShape::Fist)
		{
			V.Charge = FMath::Clamp((To - Move.StartFrame) / FMath::Max(1, Move.EndFrame - Move.StartFrame), 0.f, 1.f);
			V.Fist = Mesh->GetSocketLocation(Release->Hits[0].Bone);
		}
		return;
	}
	if (Move.Action == EGhostAction::Shoot || Set.OrbitProfile) return;
	const float FPS = Move.FPS()*Move.Rate;
	int32 Index = INDEX_NONE;
	V.Warning = 0.f;
	for (int32 I = 0; I < Move.Hits.Num(); ++I)
	{
		const auto& H = Move.Hits[I];
		const float Begin = H.Start - 2.f;
		if (I && Begin > Swing.SoundFrame + 4 && From < Begin && To >= Begin && H.Shape != EGhostHitShape::Fist)
			Play(Swing.Sound, .78f, Swing.Pitch);
		if (Boss && H.Shape != EGhostHitShape::Fist && To < H.Start)
			V.Warning = FMath::Max(V.Warning, FMath::SmoothStep(0.f, 1.f, 1.f - (H.Start - To)/(FPS * .82f)));
		if (H.Shape == EGhostHitShape::Impact && To >= H.Start && From <= H.End && I > V.LastShock)
		{
			// A ground strike must move dust even if everyone dodged or it hit multiple pawns.
			V.LastShock = I;
			auto& Shock = Push<10>(V.Bursts);
			const FVector Offset = H.OriginOffset.IsZero() ? FVector(48,0,0) : H.OriginOffset;
			Shock.Origin = Center + OwnerCharacter->GetActorQuat().RotateVector(Offset);
			Shock.Origin.Z = Center.Z - OwnerCharacter->GetSimpleCollisionHalfHeight() + 3.f;
			Shock.Axis = Forward;
			Shock.Normal = FVector::UpVector;
			Shock.Weapon = H.Presentation ? H.Presentation->Cue.Weapon :
				(Boss ? EWeapon::Boss : Drawn ? EWeapon::Katana : EWeapon::Fist);
			Shock.Size = Boss ? 1.36f : 1.f;
			Shock.Radius = H.Radius;
			Shock.Life = Boss ? .69f : .54f;
			Shock.Density = V.bPhaseTwo ? 1.3f : 1.f;
			Shock.bGround = true;
			Shock.Seed = ++V.Seed;
		}
		if (To >= Begin && From <= H.End + 2.f) Index = I;
	}
	if (V.Warning > 0.f)
	{
		const FTransform Blade = Set.Grip * UGhostBoneImpactComponent::UnshakenHand(Mesh);
		V.BladeBase = Blade.TransformPosition(Set.BladeBase);
		V.BladeTip = Blade.TransformPosition(Set.BladeTip);
	}
	const bool bLoop = Move.Action == EGhostAction::DiveLoop && Drawn && Swing.Start >= 0;
	if (!Move.Hits.IsValidIndex(Index) && !bLoop) return;
	const auto* Hit = bLoop ? nullptr : &Move.Hits[Index];
	const bool bLimb = Hit && Hit->Shape == EGhostHitShape::Fist;
	if (!bLimb && (!Drawn || (!Boss && Swing.Start < 0))) return;
	const auto* Cue = Hit && Hit->Presentation ? &Hit->Presentation->Cue : nullptr;
	const EWeapon Weapon = Boss ? EWeapon::Boss : Cue ? Cue->Weapon : bLimb ? EWeapon::Fist : EWeapon::Katana;
	if (Weapon == EWeapon::Enemy) return;
	const bool bFoot = bLimb && (Hit->Bone == TEXT("foot_r") || Hit->Bone == TEXT("foot_l"));
	const bool bHeavy = Boss || (Cue ? (Cue->bHeavy || Cue->bCounter || Cue->bCharged) : Hit && Hit->Damage >= 25.f);
	const bool bRapid = Cue ? Cue->bRapid : Move.Hits.Num() >= 3;
	const FName Bone = bLimb ? Hit->Bone : FName(TEXT("hand_r"));
	const FTransform Hand = UGhostBoneImpactComponent::UnshakenHand(Mesh, Bone);
	const FTransform Blade = Set.Grip * Hand;
	const FVector Base = bLimb ? Hand.GetLocation() - FVector::UpVector * (bFoot ? 12 : 8) : Blade.TransformPosition(Set.BladeBase);
	const FVector Tip = bLimb ? Hand.GetLocation() + FVector::UpVector * (bFoot ? 12 : 8) : Blade.TransformPosition(Set.BladeTip);
	const float Duration = bLimb ? .115f : FMath::Clamp(Swing.TrailSeconds * 1.32f, .11f, .26f);
	if (V.Window != Index && Hit)
	{
		V.Window = Index;
		++V.Stroke;
		auto& Cut = Push<3>(V.Cuts);
		Cut.Seed = ++V.Seed;
		Cut.Weapon = Weapon;
		Cut.Life = bRapid ? .125f : bHeavy ? .245f : .172f;
		Cut.Density = V.bPhaseTwo ? 1.32f : bRapid ? .65f : 1.f;
		const float Power = FMath::Clamp(Hit->PresentationScale, .66f, 1.35f);
		if (bLimb)
		{
			const bool bLeft = Bone == TEXT("hand_l") || Bone == TEXT("foot_l") ||
				Bone == TEXT("calf_l") || Bone == TEXT("lowerarm_l");
			const float Tilt = (Cue && Cue->bLaunch) || Move.Action == EGhostAction::Launcher ? 79.f : bFoot ? 24.f : 7.f;
			Cut.Origin = Center + (Hand.GetLocation() - Center)*.26;
			Cut.Forward = Forward;
			Cut.Side = (bLeft ? Right : -Right).RotateAngleAxis(Tilt, Forward);
			Cut.Radius = (bFoot ? 132.f : bHeavy ? 113.f : 82.f) * Power;
			Cut.Width = bHeavy || bFoot ? 62.f : 33.f;
			Cut.Spread = bFoot ? 3.45f : bHeavy ? 2.26f : 1.37f;
		}
		else
		{
			const float Alternating = (Index&1) ? -1.f : 1.f;
			const float Tilt = (bRapid && !Boss) ? Alternating * (23.f + (Index%3)*17.f) :
				Hit->Shape == EGhostHitShape::Impact ? -82.f : Swing.ArcTilt;
			Cut.Forward = Forward;
			Cut.Side = Right.RotateAngleAxis(Tilt, Forward) * (Swing.bReverse ? -Alternating : Alternating);
			Cut.Origin = Center + FVector::UpVector * (Boss ? 26.f : 13.f);
			const float Reach = (Boss ? 265.f : bHeavy ? 202.f : 165.f) * Swing.ReachScale;
			Cut.Radius = FMath::Clamp(Reach*Power, bHeavy ? 234.f : 120.f, Boss ? 358.f : 305.f);
			Cut.Width = Swing.Width * (Boss ? 1.65f : bRapid ? 1.02f : 1.5f);
			Cut.Spread = bHeavy ? 3.91f : bRapid ? 3.38f : 3.68f;
		}
	}
	// Interpolate the evaluated blade orientation rather than connecting the tips
	// with a straight chord. Never bridge two limbs, different attacks or teleports.
	if (!V.Path.IsEmpty() && FVector::DistSquared(V.Path.Last().Base, Base) > FMath::Square(150.)) ++V.Stroke;
	if (!V.Path.IsEmpty() && V.Path.Last().Stroke == V.Stroke)
	{
		const GhostWeaponVisuals::FEdge Prev = V.Path.Last();
		if (Prev.Tip.Equals(Tip, .4)) return;
		const FVector Axis = Prev.Tip - Prev.Base;
		const FQuat Change = FQuat::FindBetweenVectors(Axis, Tip - Base);
		const int32 Steps = FMath::Clamp(FMath::CeilToInt(Change.GetAngle() / .2), 1, 16);
		for (int32 I = 1; I < Steps; ++I)
		{
			const double T = double(I) / Steps;
			const FVector P = FMath::Lerp(Prev.Base, Base, T);
			const FVector D = FQuat::Slerp(FQuat::Identity, Change, T).RotateVector(Axis);
			Push<96>(V.Path) = {P, P+D, V.Stroke, Weapon, float(Prev.Age * (1-T)), Duration};
		}
	}
	Push<96>(V.Path) = {Base, Tip, V.Stroke, Weapon, 0, Duration};
}

bool UGhostWeaponFXComponent::CapturePose(int32 Slot, const FLinearColor& Tint)
{
	const auto& Style = Combat->CurrentSet()->Style;
	if (!Style.Silhouette) return false;
	auto* Mesh = OwnerCharacter->GetMesh();
	if (!Poses[Slot])
	{
		auto* Pose = NewObject<UPoseableMeshComponent>(GetOwner());
		auto* Mat = UMaterialInstanceDynamic::Create(Style.Silhouette, Pose);
		Poses[Slot] = Pose;
		PoseMaterials[Slot] = Mat;
		Pose->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Pose->SetGenerateOverlapEvents(false);
		Pose->SetCanEverAffectNavigation(false);
		Pose->SetCastShadow(false);
		Pose->SetSkinnedAssetAndUpdate(Mesh->GetSkeletalMeshAsset());
		for (int32 Index = 0; Index < Pose->GetNumMaterials(); ++Index) Pose->SetMaterial(Index, Mat);
		Pose->RegisterComponent();
	}
	auto* Pose = Poses[Slot].Get();
	Pose->SetWorldTransform(Mesh->GetComponentTransform());
	Pose->CopyPoseFromSkeletalComponent(Mesh);
	Pose->SetVisibility(true);
	PoseMaterials[Slot]->SetVectorParameterValue(TEXT("Tint"), Tint);
	return true;
}

void UGhostWeaponFXComponent::SpawnEcho()
{
	if (EchoCount >= MaxSwingEchoes || !CapturePose(EchoCount, EchoTint)) return;
	EchoAges[EchoCount++] = 0;
	EchoCooldown = .052f;
}

void UGhostWeaponFXComponent::UpdatePerfectEcho()
{
	if (PerfectEchoLifetime <= 0.f) return;
	const float Age = float(GetWorld()->GetTimeSeconds() - PerfectEchoAt);
	if (Age < -UE_KINDA_SMALL_NUMBER) return;
	if (Age >= PerfectEchoLifetime)
	{
		ResetPerfectDodge();
		return;
	}
	// This tick runs after the mesh update. Copy once and leave the pose fixed in world space.
	if (!Poses[PerfectEchoSlot] || !Poses[PerfectEchoSlot]->IsVisible())
	{
		if (!CapturePose(PerfectEchoSlot, FLinearColor(.36f, .92f, 1.f)))
		{
			ResetPerfectDodge();
			return;
		}
	}
	const float Fade = 1.f - FMath::SmoothStep(0.f, PerfectEchoLifetime, Age);
	PoseMaterials[PerfectEchoSlot]->SetScalarParameterValue(TEXT("Opacity"), .68f * Fade);
}

void UGhostWeaponFXComponent::ResetPerfectDodge()
{
	PerfectEchoLifetime = 0.f;
	if (IsValid(Poses[PerfectEchoSlot])) Poses[PerfectEchoSlot]->SetVisibility(false);
}

void UGhostWeaponFXComponent::PlayImpact(const FGhostResolvedHit& Hit, const UGhostImpactProfile* Profile)
{
	const FVector* At = &Hit.Contact.ImpactPoint;
	if (!Hit.bFirstInWindow && !Hit.bBrokePoise) return;
	const auto& Cue = Hit.Cue;
	const double Now = GetWorld()->GetAudioTimeSeconds();
	const float Recovery = FMath::SmoothStep(0.f,.12f,float(Now-LastSound));
	const float Level = (.53f + .47f*Recovery) * (Cue.bRapid ? .72f : 1.f);
	LastSound = Now;
	if (Profile) Play(Profile->Sound, Level * Profile->ImpactVolume, Swing.Pitch, At);
	const auto* Layers = Hit.Profile;
	if (!Layers) return;
	const bool bShot = Cue.Weapon == EGhostWeaponFeel::Gun;
	const float Pitch = (Cue.bHeavy ? .86f : 1.f) + Cue.Side*.031f;
	Play(Layers->TransientLayer, Level * (bShot ? .37f : .58f), Pitch, At);
	Play(Layers->TailLayer, Level * (bShot ? .14f : Cue.bHeavy ? .54f : .25f), Pitch, At);
	if (Hit.bBrokePoise) Play(Layers->BreakLayer, .82f, .92f, At);
	else if (Hit.bArmored) Play(Layers->ArmorLayer, Level * (bShot ? .16f : .35f), Pitch, At);
}

void UGhostWeaponFXComponent::Impact(const FGhostResolvedHit& Hit, const UGhostImpactProfile* Profile)
{
	using namespace GhostWeaponVisuals;
	PlayImpact(Hit, Profile);
	if (!Visuals) return;
	// The moon blades own their violet contact layer. Keep the generic armor shatter.
	if (Hit.Cue.Weapon == EGhostWeaponFeel::Orbit && !Hit.bBrokePoise && !Hit.bKilled &&
		!Hit.Cue.bSlam && !Hit.Cue.bCounter && Hit.Cue.Stop > 0.f) return;
	const auto& C = Hit.Contact;
	const auto& Cue = Hit.Cue;
	auto& B = Push<10>(Visuals->Bursts);
	B.Weapon = Cue.Weapon;
	B.Origin = C.ImpactPoint;
	B.Axis = Cue.Weapon == EWeapon::Fist ? C.AttackDirection : C.SlashDirection;
	B.Normal = C.ImpactNormal.GetSafeNormal(UE_SMALL_NUMBER, -C.AttackDirection);
	B.bHeavy = Cue.bHeavy || Cue.bCounter || Cue.bCharged || Cue.bSlam || Hit.bKilled;
	B.bArmor = Hit.bArmored;
	B.bBreak = Hit.bBrokePoise;
	B.Size = FMath::Clamp((Profile ? Profile->Size : 1.f)*FMath::Sqrt(FMath::Max(.3f,Cue.Strength)), .5f, 1.65f);
	if (Cue.Weapon == EWeapon::Fist) B.Size = FMath::Max(B.Size, B.bHeavy ? 1.28f : .89f);
	if (B.bBreak) B.Size = 1.5f;
	B.Radius = Profile && !Profile->bGroundWave ? Profile->RingRadius : 0.f;
	B.Density = (Cue.bRapid ? .64f : 1.f) * (Profile ? FMath::Clamp(Profile->FragmentDensity,0.f,2.f) : 1.f);
	B.Life = B.bBreak ? .58f : B.bHeavy ? .41f : .29f;
	B.Seed = ++Visuals->Seed;
	if (IsValid(C.Victim.Get()))
	{
		auto* Victim = C.Victim->FindComponentByClass<UGhostWeaponFXComponent>();
		if (Victim && Victim->Visuals && Cue.Weapon != EWeapon::Gun)
			Victim->Visuals->SkidTime = B.bHeavy ? .72f : .26f;
	}
	// Preserve authored Niagara bursts alongside the geometry, bounded independently.
	const float Scale = GhostFeedback::ParticleScale();
	if (Profile && Profile->Sparks && Scale > 0.f && Cue.Weapon != EWeapon::Gun)
	{
		Systems.RemoveAll([](const auto& Entry) { return !Entry.IsValid() || !Entry->IsActive(); });
		const int32 Budget = FMath::Clamp(FMath::CeilToInt(Scale*6.f), 1, 10);
		if (Systems.Num() >= Budget) return;
		const FVector Spray = Profile->bGroundWave ? FVector::UpVector :
			(B.Axis + FVector::UpVector * .5 + B.Normal * .4).GetSafeNormal();
		auto* System = UNiagaraFunctionLibrary::SpawnSystemAtLocation(this, Profile->Sparks,
			B.Origin, FRotationMatrix::MakeFromZ(Spray).Rotator(), FVector::OneVector, true, true, ENCPoolMethod::None);
		if (System) Systems.Add(System);
	}
}

void UGhostWeaponFXComponent::Gunshot(const FGhostHitWindow& Shot, FVector Start, FVector End,
	const FHitResult* Scenery, bool bVolley)
{
	using namespace GhostWeaponVisuals;
	if (!Visuals || !Shot.TracerMaterial) return;
	auto& Ray = Push<8>(Visuals->Rounds);
	Ray.Start = Start;
	Ray.End = End;
	Ray.Seed = ++Visuals->Seed;
	Ray.bVolley = bVolley;
	if (!Scenery) return;
	auto& Hit = Push<10>(Visuals->Bursts);
	Hit.Origin = End;
	Hit.Normal = Scenery->ImpactNormal.GetSafeNormal(UE_SMALL_NUMBER, -OwnerCharacter->GetActorForwardVector());
	Hit.Axis = (End - Start).GetSafeNormal(UE_SMALL_NUMBER, -Hit.Normal).MirrorByVector(Hit.Normal);
	Hit.bWall = true;
	Hit.Weapon = EWeapon::Gun;
	Hit.Seed = ++Visuals->Seed;
	Hit.Size = .67f;
	Hit.Radius = 0;
	Hit.Density = 1.f;
}

void UGhostWeaponFXComponent::SampleMotion(float Delta)
{
	using namespace GhostWeaponVisuals;
	auto& V = *Visuals;
	V.SkidTime = FMath::Max(0.f, V.SkidTime - Delta);
	if (!(V.bSliding || V.SkidTime > 0.f) || !OwnerCharacter->GetCharacterMovement()->IsMovingOnGround())
	{
		V.bPlanted = false;
		V.Drift = 0.f;
		return;
	}
	const FVector Feet = OwnerCharacter->GetActorLocation() -
		FVector::UpVector * (OwnerCharacter->GetSimpleCollisionHalfHeight() - 2.f);
	const FVector DeltaP = V.bPlanted ? Feet - V.LastFeet : FVector::ZeroVector;
	V.LastFeet = Feet;
	if (!V.bPlanted || DeltaP.SizeSquared2D() > FMath::Square(130.))
	{
		V.bPlanted = true;
		V.Drift = 0.f;
		return;
	}
	const float Distance = float(DeltaP.Size2D());
	if (Distance < 58.f*Delta || Combat->IsFrozen()) return;
	V.Drift += Distance;
	const float Width = OwnerCharacter->GetSimpleCollisionRadius();
	const float Spacing = Width * .45f;
	if (V.Drift < Spacing) return;
	auto& Trail = Push<9>(V.Skids);
	Trail.Along = DeltaP.GetSafeNormal2D() * FMath::Min(V.Drift, 80.f);
	Trail.Origin = Feet;
	Trail.Seed = ++V.Seed;
	Trail.Width = Width;
	V.Drift = 0.f;
}

void UGhostWeaponFXComponent::Reset()
{
	EndSwing();
	ResetPerfectDodge();
	for (auto& Pose : Poses) if (IsValid(Pose)) Pose->SetVisibility(false);
	for (auto& System : Systems) if (System.IsValid()) System->DeactivateImmediate();
	Systems.Reset();
	for (auto& Voice : Voices) if (Voice.IsValid()) Voice->Stop();
	Voices.Reset();
	LastSound = -1.;
	if (Visuals) *Visuals = GhostWeaponVisuals::FState{};
	if (Surface) Surface->ClearAllMeshSections();
	bHasGeometry = false;
}

void UGhostWeaponFXComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	Reset();
	Super::EndPlay(Reason);
}

void UGhostWeaponFXComponent::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
	Super::TickComponent(Delta, Type, Tick);
	if (!Combat || !Combat->CurrentSet()) return;
	UpdatePerfectEcho();
	if (bEcho && EchoCount < MaxSwingEchoes && !Combat->IsFrozen() && (EchoCooldown -= Delta) <= 0)
		SpawnEcho();
	for (int32 I = 0; I < MaxSwingEchoes; ++I)
	{
		if (!Poses[I] || !Poses[I]->IsVisible()) continue;
		const float Fade = 1 - (EchoAges[I] += Delta) / .19f;
		if (Fade <= 0) Poses[I]->SetVisibility(false);
		else PoseMaterials[I]->SetScalarParameterValue(TEXT("Opacity"), .28f * Fade);
	}
	if (!Visuals) return;
	SampleMotion(Delta);
	if (Visuals->IsVisible() || bHasGeometry) DrawSurface();
	Visuals->Age(Delta, Combat->IsFrozen() ? Delta * .22f : Delta);
}
