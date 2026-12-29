#include "Combat/GhostExecutionComponent.h"

#include "Camera/PlayerCameraManager.h"
#include "Characters/GhostCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostOrbitBladeComponent.h"
#include "Components/AudioComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Feedback/GhostCombatAudioBus.h"
#include "Feedback/GhostCombatAudioProfile.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "Feedback/GhostMoonFXComponent.h"
#include "Feedback/GhostWeaponFXComponent.h"
#include "GameFramework/Character.h"
#include "GhostExecutionWeapons.h"
#include "GhostSurfaceBatch.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Sound/SoundBase.h"

namespace GhostJudgment
{
using GhostSlash::FBatch;
static const FLinearColor Ice(.038f,.53f,1.f);
static const FLinearColor Crystal(.73f,.97f,1.f);
static const FLinearColor Arcane(.37f,.052f,1.f);
static const FLinearColor Violet(.91f,.19f,1.f);
static const FLinearColor Deep(.018f,.002f,.046f);

static void Sound(UGhostExecutionComponent* Context, TArray<TWeakObjectPtr<UAudioComponent>>& Voices,
	USoundBase* Asset, FVector At, float Volume, float Pitch)
{
	if (!Asset) return;
	if (auto* Voice = UGameplayStatics::SpawnSoundAtLocation(Context,Asset,At,FRotator::ZeroRotator,Volume,Pitch))
		Voices.Add(Voice);
#if !UE_BUILD_SHIPPING
	if (FParse::Param(FCommandLine::Get(),TEXT("GhostAudioLog")))
		UE_LOG(LogTemp,Display,TEXT("GHOST_SFX frame=%llu id=%s volume=%.3f pitch=%.3f"),
			GFrameCounter,*Asset->GetName(),Volume,Pitch);
#endif
}

static void Line(FBatch& B, FVector A, FVector End, FVector Plane, float Width, FLinearColor Tint, float Alpha)
{
	const FVector Side = Plane.Cross(End-A).GetSafeNormal()*Width;
	for (int32 I = 0; I <= 1; ++I)
	{
		const FVector At = I ? End : A;
		B.Point(At-Side,Tint,0);
		B.Point(At,Tint,Alpha);
		B.Point(At+Side,Tint,0);
	}
	B.Bridge(3);
}

// Disconnected, offset strokes. Leave open sectors between luminous runes.
static void Seal(FBatch& Light, FVector Origin, float Radius, float Angle, float Alpha)
{
	if (Alpha <= 0.f) return;
	const FVector X = FVector::ForwardVector, Y = FVector::RightVector, Z = FVector::UpVector;
	for (int32 I = 0; I < 12; ++I)
	{
		const float A = Alpha*FMath::Square(.5f+.5f*FMath::Cos(I*1.43f+Angle*.08f));
		const FVector Dir = X.RotateAngleAxis(I*30,Z), Lateral = Y.RotateAngleAxis(I*30,Z);
		const FVector Base = Origin+Dir*(Radius*(I%3 ? .83 : .61));
		const FVector Tip = Base + Dir*17 + Lateral*(I%2 ? 8 : -8);
		Line(Light,Base-Lateral*17,Tip,Z,3.f,Arcane,A*.84f);
		Line(Light,Tip,Base+Lateral*14,Z,1.7f,Crystal,A*.85f);
		Line(Light,Base-Dir*14,Base+Dir*5,Z,2.f,Violet,A);
	}
}

static void Bolt(FBatch& Light, FVector Point, FVector Eye, float Strength, float Phase, int32 Seed)
{
	FRandomStream Noise(Seed);
	const FVector Z = FVector::UpVector;
	const FVector Axis = Z.Cross(Eye).GetSafeNormal(UE_SMALL_NUMBER,FVector::RightVector);
	FVector Prev = Point;
	for (int32 I = 1; I <= 16; ++I)
	{
		const float Spread = (I%3 == 0 ? 47.f : 23.f);
		const FVector Path = Point + Z*(I*39) + Axis*Noise.FRandRange(-Spread,Spread);
		const FVector End = Path + Axis*(10.f*FMath::Sin(I+Phase*4));
		Line(Light,Prev,End,Eye,22.f,Arcane,.24f*Strength);
		Line(Light,Prev,End,Eye,4.5f,Crystal,.82f*Strength);
		if (I%5 == 0) Line(Light,Prev,End+Axis*(I%2 ? 74 : -74)-Z*54,Eye,3.f,Violet,.48f*Strength);
		Prev = End;
	}
}

static void BindBlade(FBatch& Light,const ACharacter& Target,FVector Eye,float Frame,float Remaining)
{
	const auto* Combat = Target.FindComponentByClass<UGhostCombatComponent>();
	if (!Combat || !Combat->MoveSet || Remaining<=0.f) return;
	const auto& Set = *Combat->MoveSet;
	const FTransform Grip = Set.Grip * Target.GetMesh()->GetSocketTransform(TEXT("hand_r"));
	const FVector Hilt = Grip.TransformPosition(Set.BladeBase);
	const FVector Blade = Grip.TransformVector(Set.BladeTip-Set.BladeBase);
	const FVector Right = Grip.GetUnitAxis(EAxis::X), Up = Grip.GetUnitAxis(EAxis::Y);
	const float Reach = FMath::SmoothStep(5.f,30.f,Frame);
	const float Pressure = 1.f-FMath::SmoothStep(0.f,18.f,Remaining);
	for (int32 Side : {-1,1})
	{
		FVector Previous = Hilt;
		for (int32 I=1; I<=60; ++I)
		{
			const double T = I/60.;
			const double Phase = T*UE_TWO_PI*3.5 + Side*Frame*.15;
			const double Radius = (12.-Pressure*9.)*FMath::Sin(T*UE_PI)*Side;
			const FVector P = Hilt+Blade*(T*Reach)+(Right*FMath::Cos(Phase)+Up*FMath::Sin(Phase))*Radius;
			Line(Light,Previous,P,Eye,3.f,Violet,Reach*.53f);
			Line(Light,Previous,P,Eye,1.13f,Crystal,Reach*(.46f+.5f*Pressure));
			Previous = P;
		}
	}
}

static void Blade(FBatch& Ink, FBatch& Light, FVector Origin, FVector Front, FVector Side,
	float T, float Radius, FLinearColor Edge)
{
	const float Head = FMath::Min(1.f,.25f+T*1.55f);
	const float Tail = FMath::Max(0.f,T*1.5f-.63f);
	const float Fade = 1.f-FMath::SmoothStep(.62f,1.f,T);
	for (int32 I = 0; I <= 42; ++I)
	{
		const float Progress = I/42.f;
		const float Angle = (FMath::Lerp(Tail,Head,Progress)-.5f)*3.7f;
		const FVector Ray = Front*FMath::Cos(Angle) + Side*FMath::Sin(Angle);
		const float W = FMath::Sin(Progress*UE_PI);
		const FVector P = Origin + Ray*(Radius*(.79f+.21f*W));
		const float A = Fade*FMath::Min(W*5,1.f);
		Ink.Point(P-Ray*(W*Radius*.45f),Deep,0);
		Ink.Point(P-Ray*(W*Radius*.13f),Deep,A*.76f);
		Ink.Point(P,Edge,0);
		Light.Point(P-Ray*(W*Radius*.16f),Edge,0);
		Light.Point(P-Ray*4,Edge,A*.23f);
		Light.Point(P,Crystal,A*.61f);
		Light.Point(P+Ray*2.7,Edge,0);
		if (I)
		{
			Ink.Bridge(3);
			Light.Bridge(4);
		}
	}
}
}

void UGhostExecutionComponent::EffectsAt(float Before)
{
	using namespace GhostJudgment;
	using Weapon = EGhostExecutionWeapon;
	const auto* Target = Other.Body.Get();
	if (!Target) return;
	const bool bStaff = Scene.IsMage() && (Scene.Weapon==Weapon::Legacy || Scene.Weapon==Weapon::Staff);
	const FVector At = Target->GetMesh()->GetSocketLocation(TEXT("spine_04"));
	auto* Audio = GetWorld()->GetSubsystem<UGhostCombatAudioBus>();
	if (Audio)
		Audio->ExecutionBeat((Scene.KillFrame-Frame)/FMath::Max(.01f,30.f*Scene.PlayRate*UGameplayStatics::GetGlobalTimeDilation(this)),At);
	const bool bRender = FApp::CanEverRender() && Hero->GetNetMode() != NM_DedicatedServer;
	if (Scene.Weapon==Weapon::Orbit) PoseBlades(*Hero,Scene,Frame,bKilled ? KillPoint : At);
	auto Emit = [&](UNiagaraSystem* System, FVector Where, float Size)
	{
		if (!System || !bRender || GhostFeedback::ParticleScale() <= 0.f || Effects.Num() >= 8) return;
		if (auto* Effect = UNiagaraFunctionLibrary::SpawnSystemAtLocation(this,System,Where,
			FRotator::ZeroRotator,FVector::OneVector*Size,true,true,ENCPoolMethod::None))
			Effects.Add(Effect);
	};
	auto Foley = [&](EGhostFoley Kind, FVector Where, int32 Index, float Gain, float Pitch)
	{
		const auto* Bank = Audio ? Audio->Profile() : nullptr;
		const auto* Layer = Bank ? Bank->Layers.Find(Kind) : nullptr;
		if (!Layer || Layer->Variations.IsEmpty()) return;
		Sound(this,Voices,Layer->Variations[Index%Layer->Variations.Num()],Where,Gain*Layer->Gain*Bank->Gain,Pitch);
	};
	auto Element = [&](FName Name, FVector Where, float Volume, float Pitch)
	{
		if (GhostFeedback::Audio())
			if (const auto* FX = Hero->FindComponentByClass<UGhostWeaponFXComponent>())
				Sound(this,Voices,FX->ElementSounds.FindRef(Name),Where,Volume,Pitch);
	};
	if (Before < 0)
	{
		switch (Scene.Weapon)
		{
		case Weapon::Fist: Foley(EGhostFoley::ExhaleF,Stage.Origin,Scene.bComplex ? 2 : 0,.4f,1.12f); break;
		case Weapon::Guns: Foley(EGhostFoley::Plate,Stage.Origin,1,.3f,1.3f); break;
		case Weapon::Axe: Foley(EGhostFoley::Pull,Stage.Origin,0,.43f,.86f); break;
		case Weapon::Orbit: Element(TEXT("RiftCut"),Stage.Origin,.36f,1.23f); break;
		case Weapon::Briar: Element(TEXT("Wind"),Stage.Origin,.45f,1.35f); break;
		default: Sound(this,Voices,Profile->ChargeSound,Stage.Origin,.44f,bStaff ? .91f : 1.1f); break;
		}
		if (bStaff) Emit(Profile->Arcane,Hero->GetMesh()->GetSocketLocation(TEXT("hand_r")),.8f);
	}
	// Every crossed contact gets its accent, even across a long frame. Damage
	// stays exclusively in Strike. The two barrels share the last contact.
	for (int32 I=0; I<=Scene.Beats.Num(); ++I)
	{
		const bool bFinal = I==Scene.Beats.Num();
		if (bFinal && !bKilled) break;
		const int32 Beat = bFinal ? Scene.KillFrame : Scene.Beats[I];
		if (Before >= Beat || Frame < Beat) continue;
		const FVector Accent = bFinal ? KillPoint : Scene.Style == EGhostExecutionStyle::ThunderCourt ?
			Stage.TargetOrigin + Stage.Right.RotateAngleAxis(Beat*13.f,FVector::UpVector)*105 : At;
		switch (Scene.Weapon)
		{
		case Weapon::Guns:
		{
			const bool bBoth = bFinal && !Scene.bComplex;
			for (int32 Hand=0; Hand<2; ++Hand)
			{
				if (!bBoth && Hand!=(I%2)) continue;
				if (const auto* Gun = Barrel(*Hero,Hand!=0))
					Sound(this,Voices,Gun->ShotSound,Hero->GetMesh()->GetSocketLocation(Gun->Bone),
						bBoth ? .48f : .65f, Hand ? 1.035f : .965f);
			}
			break;
		}
		case Weapon::Fist:
			Foley(Scene.bComplex && I==1 ? EGhostFoley::Fall : bFinal ? EGhostFoley::ImpactBone : EGhostFoley::Body,
				Accent,I,bFinal ? .89f : .65f,bFinal ? .84f : 1.18f-I*.053f);
			break;
		case Weapon::Axe: Foley(EGhostFoley::Chop,Accent,I,bFinal ? .82f : .48f,bFinal ? .8f : 1.05f); break;
		case Weapon::Orbit:
			Element(bFinal ? TEXT("RiftBurst") : TEXT("RiftCut"),Accent,bFinal ? .74f : .43f,1.12f-I*.085f);
			if (auto* Moon = Hero->FindComponentByClass<UGhostMoonFXComponent>())
				Moon->Impact(Accent,false,Scene.bComplex && I==0 ? FVector::UpVector : Stage.Right,bFinal);
			break;
		case Weapon::Briar:
			Foley(bFinal ? EGhostFoley::Burst : EGhostFoley::Tear,Accent,I,bFinal ? .71f : .37f,1.36f-I*.1f);
			if (bFinal) Element(TEXT("Wind"),Accent,.62f,.81f);
			break;
		default:
			if (!bFinal)
			{
				if (bStaff) Emit(Profile->Arcane,Accent,.73f);
				Sound(this,Voices,bStaff ? Profile->ChargeSound.Get() : Profile->BladeSound.Get(),Accent,.39f,1.13f-Beat*.003f);
			}
			break;
		}
	}
	for (const auto& Window : Scene.Swings)
	{
		if (Before >= Window.X || Frame < Window.X) continue;
		if (Scene.Weapon==Weapon::Axe)
			Foley(EGhostFoley::AxeWind,Hero->GetActorLocation(),Window.X,.72f,Window.Y<Scene.KillFrame ? 1.08f : .84f);
		else if (Scene.DrawsSword())
			Sound(this,Voices,Profile->BladeSound,Lead.Body->GetActorLocation(),.72f,Scene.IsBoss() ? .71f : .94f);
	}
	if (bKilled && Before < Scene.KillFrame && Frame >= Scene.KillFrame)
	{
		if (bStaff) Emit(Profile->Arcane,KillPoint,Scene.IsBoss() ? 1.38f : 1.f);
		if (Scene.DrawsSword() || bStaff || Scene.Weapon==Weapon::Axe)
			Sound(this,Voices,Profile->EndSound,KillPoint,Scene.IsBoss() ? .65f : .82f,Scene.IsBoss() ? .72f : .96f);
		if (auto* FX = Hero->FindComponentByClass<UGhostWeaponFXComponent>())
		{
			if (Scene.Style == EGhostExecutionStyle::GiantBlade) FX->IceFan(KillPoint,Stage.Forward);
			if (Scene.Style == EGhostExecutionStyle::ThunderCourt) FX->Storm(KillPoint);
		}
	}
	if (bRender && Profile->Ink && Profile->Glow) DrawEffects();
}

void UGhostExecutionComponent::DrawEffects()
{
	using namespace GhostJudgment;
	using Weapon = EGhostExecutionWeapon;
	if (!Surface)
	{
		Surface = NewObject<UProceduralMeshComponent>(Hero,NAME_None,RF_Transient);
		Surface->SetCastShadow(false);
		Surface->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Surface->SetGenerateOverlapEvents(false);
		Surface->SetCanEverAffectNavigation(false);
		Surface->SetMaterial(0,Profile->Ink);
		Surface->SetMaterial(1,Profile->Glow);
		Surface->SetTranslucentSortPriority(6);
		Surface->RegisterComponent();
	}
	FBatch Ink, Light;
	const auto* Target = Other.Body.Get();
	const auto* Cam = UGameplayStatics::GetPlayerCameraManager(this,0);
	const FQuat Camera = Cam ? Cam->GetCameraRotation().Quaternion() : Hero->GetActorQuat();
	const FVector Eye = -Camera.GetForwardVector(), Side = Camera.GetRightVector(), Up = Camera.GetUpVector();
	const FVector Z = FVector::UpVector;
	const FVector Floor = Stage.TargetOrigin - Z*(Target->GetSimpleCollisionHalfHeight()-3.f);
	const FVector Origin = Target->GetMesh()->GetSocketLocation(TEXT("spine_04"));
	const float K = Frame-Scene.KillFrame;
	const float Size = Scene.IsBoss() ? 1.61f : 1.f;
	const float Density = GhostFeedback::ParticleScale();
	const bool bLegacy = Scene.Weapon==Weapon::Legacy;
	const FLinearColor Tint = bLegacy ? (Scene.IsMage() ? Violet : Ice) : WeaponTint(Scene.Weapon);
	if (!bLegacy)
	{
		FBatch Glass;
		const GhostWeaponVisuals::FView View{Ink, Light, Glass, Eye, Side, Up, Density};
		const FWeaponView Performance{View,Scene,*Hero,*Target,Frame,Origin,Floor,KillPoint};
		Performance.Draw();
	}
	if ((bLegacy && Scene.IsMage()) || Scene.Weapon==Weapon::Staff)
	{
		if (Stage.bDuel) BindBlade(Light,*Target,Eye,Frame,-K);
		const float Warm = FMath::SmoothStep(0.f,bLegacy ? 16.f : 7.f,Frame);
		const float Fade = Warm*(1.f-FMath::SmoothStep(0.f,16.f,K));
		const bool bVoid = Scene.Style == EGhostExecutionStyle::VoidCollapse;
		const float Radius = (bVoid ? 154.f : 127.f)*Size*(.52f+.48f*Warm);
		Seal(Light,Floor,Radius,Frame*(bVoid ? -2.3f : 1.55f),Fade);
		const FVector Hand = Hero->GetMesh()->GetSocketLocation(TEXT("hand_r"));
		Light.Star(Hand,Side*23,Up*9,Arcane,Fade*.69f);
		if (bVoid)
		{
			const float Collapse = FMath::SmoothStep(-13.f,.1f,K);
			const float Core = (1.f-Collapse)*62.f*Warm;
			Ink.Halo(Origin+Eye*24,Side*Core,Up*Core,Deep,Fade);
			for (int32 I = 0; I < 3; ++I)
			{
				const FVector Tilt = Side.RotateAngleAxis(Frame*4.f+I*60,Eye);
				const FVector At = Origin + Eye.Cross(Tilt)*Core*.32;
				Line(Light,At-Tilt*Core,At+Tilt*Core,Eye,3.f,Violet,Fade*.58f);
			}
			const int32 Count = FMath::RoundToInt(48*Density);
			for (int32 I = 0; I < Count; ++I)
			{
				const float T = FMath::Frac(I*.6145f+Frame*.034f);
				const FVector D = Side.RotateAngleAxis(133.f*I + 248.f*T,Eye);
				const FVector Ray = Eye.Cross(D);
				const FVector P = Origin + D*((1.f-T)*Radius*1.52f+Core);
				Light.Star(P,(Ray-D*.41)*16,D*2.2,I%3 ? Violet : Crystal,FMath::Sin(UE_PI*T)*Fade*.54f);
			}
		}
		else
		{
			Seal(Light,Floor+Z*(307*Size),Radius*.72f,-Frame*2.1f,Fade*.69f);
			if (Scene.IsBoss())
			{
				const float Pull = FMath::SmoothStep(12.f,68.f,Frame);
				for (int32 I=0; I<21 && !bKilled; ++I)
				{
					const FVector D = Stage.Forward.RotateAngleAxis(I*137.f+Frame*1.95f,Z);
					const FVector Cloud = Floor + D*((120+I*10)*(1.-.63*Pull)) + Z*(343+I%5*19);
					Ink.Star(Cloud,Side*190,Up*87,Deep,Fade*.76f);
					Light.Star(Cloud-Z*31,Side*118,Up*27,Arcane,Fade*.075f*(1+FMath::Cos(I+Frame*.41f)));
				}
				for (int32 Beat : Scene.Beats)
				{
					const float Age = Frame-Beat;
					if (Age < 0.f || Age > 9.f) continue;
					const FVector Point = Floor + Stage.Right.RotateAngleAxis(Beat*13.f,Z)*(Radius*.49f);
					Bolt(Light,Point,Eye,1.f-Age/9.f,Frame,Beat);
				}
			}
			else if (K < 0.f || (!bLegacy && K<6.f))
			{
				// Two sets of chains climb past each other. The top follows the
				// lifted chest, then both ends contract into the real kill point.
				const float Close = FMath::SmoothStep(-12.f,bLegacy ? 1.5f : 0.f,K);
				const FVector Bottom = FMath::Lerp(Floor,Origin,Close*.84f);
				const FVector Crown = Origin + Z*((120.f-76.f*Close)*Warm);
				for (int32 I = 0; I < (bLegacy ? 8 : 2); ++I)
				{
					const float Sign = I%2 ? -1.f : 1.f;
					const float Catch = !bLegacy && Scene.Beats.IsValidIndex(I+1) ?
						FMath::SmoothStep(-5.f,0.f,Frame-Scene.Beats[I+1]) : 0.f;
					const float Loosen = bLegacy ? 0.f : FMath::SmoothStep(0.f,6.f,K);
					auto Path = [&](float T)
					{
						const float Angle = bLegacy ? I*45.f + Sign*(Frame*.82f+T*148.f)
							: I*180.f+Sign*(T*320.f+Frame*3.7f+64.f*Catch);
						const FVector D = Stage.Forward.RotateAngleAxis(Angle,Z);
						const float R = Radius*(1.f-.87f*Close + Loosen*.68f)*(1.f-.34f*Catch)*(.33f+.79f*FMath::Sin(UE_PI*T));
						return FMath::Lerp(Bottom,Crown,T) + D*R;
					};
					FVector Prev = Path(0);
					for (int32 J = 1; J <= 28; ++J)
					{
						const float U = J/28.f*Warm;
						const FVector Next = Path(U);
						const FVector Link = (Prev+Next)*.5;
						const FVector Long = (Next-Prev)*.59;
						const FVector Short = Eye.Cross(Long).GetSafeNormal()*(J%2 ? 1.4 : 3.8);
						const float A = Fade*(1.f-Loosen)*(.7f+.27f*FMath::Sin(U*15.f-Frame*.49f+I));
						Line(Ink,Prev,Next,Eye,8.6f,Deep,A);
						Line(Light,Prev,Next,Eye,13.f,Arcane,A*.19f);
						for (int32 S : {-1,1})
						{
							Line(Light,Link-Long,Link+Short*S,Eye,1.35f,Violet,A*.68f);
							Line(Light,Link+Short*S,Link+Long,Eye,1.23f,Crystal,A*.42f);
						}
						Prev = Next;
					}
					const FVector Glint = Path(FMath::Frac(Frame*.048f+I*.618f)*Warm);
					Light.Star(Glint,Up*15,Side*4,Crystal,Fade*(1.f-Loosen));
					Light.Star(Glint,Side*26,Up*4,Arcane,Fade*(1.f-Loosen));
				}
			}
			if (bKilled && Scene.IsBoss() && K < 16.f)
				for (int32 I=0; I<7; ++I)
				{
					const FVector D = Stage.Forward.RotateAngleAxis(I*51.f,Z);
					const FVector Mid = Floor+D*54+Z.Cross(D)*(15*FMath::Sin(Frame+I));
					Line(Light,Floor,Mid,Z,3.f,Crystal,Fade);
					Line(Light,Mid,Floor+D*(110+I*14),Z,3.f,Violet,Fade);
				}
		}
	}
	for (const auto& Sweep : Scene.Swings)
	{
		if (Frame < Sweep.X || Frame > Sweep.Y || !GhostFeedback::Trails()) continue;
		const bool bAxe = Scene.Weapon==Weapon::Axe;
		if (!bAxe && !Scene.DrawsSword()) continue;
		const auto* Player = Cast<AGhostCharacter>(Hero);
		const auto* Grip = bAxe ? VisibleWeapon(*Hero) : Combat->MoveSet.Get();
		if (Grip && Player && (bAxe || Player->GetSword()))
		{
			const FTransform Pose = bAxe ? Grip->Grip*Hero->GetMesh()->GetSocketTransform(TEXT("hand_r")) :
				Player->GetSword()->GetComponentTransform();
			const FVector Root = Pose.TransformPosition(Grip->BladeBase);
			const FVector Tip = Pose.TransformPosition(Grip->BladeTip);
			const FVector Edge = Tip+(Tip-Root)*(Scene.IsBoss() ? .73 : .13);
			Line(Ink,Root,Edge,Eye,12.f,Tint,.75f);
			Line(Light,Root,Edge,Eye,3.f,Crystal,.87f);
			if (Scene.IsBoss() && bKilled) Line(Light,Edge,KillPoint,Eye,4.f,Ice,1.f-K/6.f);
		}
		const float Tilt = bLegacy ? 29.f : Scene.bComplex ? -42.f : 8.f;
		const FVector Axis = bAxe ? (Sweep.Y<Scene.KillFrame ? Z : -Z) :
			Scene.IsBoss() ? -Z : Stage.Right.RotateAngleAxis(Stage.Side*Tilt,Stage.Forward);
		Blade(Ink,Light,Hero->GetActorLocation()+Z*18,Stage.Forward,Axis,
			(Frame-Sweep.X)/(Sweep.Y-Sweep.X),(bAxe ? 148.f : 132.f)*Size,Tint);
	}
	if (bKilled && K < 19.f && GhostFeedback::Contact())
	{
		const float T = K/19.f;
		const float Flash = 1.f-FMath::SmoothStep(.03f,.35f,T);
		const float A = FMath::Square(1.f-T);
		const FVector Point = KillPoint + Eye*9;
		const float Angle = Scene.Weapon==Weapon::Guns ? 0.f :
			(Scene.Weapon==Weapon::Axe || Scene.Weapon==Weapon::Fist) ? 88.f : Scene.IsMage() ? 71.f : -24.f;
		const FVector Axis = Side.RotateAngleAxis(Angle,Eye);
		const FVector Across = Eye.Cross(Axis);
		Light.Star(Point,Axis*(148*Size),Across*(5*Size),Crystal,Flash);
		Light.Star(Point,Across*(83*Size),Axis*(3*Size),Tint,Flash);
		FRandomStream Random(19);
		const int32 N = FMath::RoundToInt(Density*(Scene.IsMage() ? 126 : 74)*Size);
		for (int32 I = 0; I < N; ++I)
		{
			const FVector D = Random.VRand();
			const bool bCage = Scene.Style == EGhostExecutionStyle::StarCage;
			const float Travel = bCage ? FMath::Abs(K-3.f)/9.f : 1.f-A;
			const FVector P = Point + D*(Random.FRandRange(64.f,183.f)*Size*Travel) - Z*(66*T*T);
			const FVector Width = Eye.Cross(D)*Random.FRandRange(.74f,3.9f);
			const FVector Length = D*Random.FRandRange(4,18);
			Ink.Star(P,Length*1.6,Width*2,Deep,A);
			Light.Star(P,Length,Width,I%4 ? Tint : Crystal,(1.f-T)*.76f);
			if (!Scene.IsMage() && I%4 == 0)
				Ink.Star(P,Side*28,Up*17,Tint,A*.19f);
		}
	}
	Ink.Apply(Surface,0);
	Light.Apply(Surface,1);
}

void UGhostExecutionComponent::ClearEffects()
{
	if (IsValid(Hero) && Scene.Weapon==EGhostExecutionWeapon::Orbit)
		if (auto* Blades = Hero->FindComponentByClass<UGhostOrbitBladeComponent>()) Blades->EndExecutionPose();
	for (auto& Voice : Voices) if (Voice.IsValid()) Voice->Stop();
	Voices.Reset();
	for (auto& FX : Effects) if (FX.IsValid()) FX->DeactivateImmediate();
	Effects.Reset();
	if (IsValid(Surface)) Surface->ClearAllMeshSections();
}
