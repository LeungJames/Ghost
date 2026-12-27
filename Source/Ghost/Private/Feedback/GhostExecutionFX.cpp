#include "Combat/GhostExecutionComponent.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/SkeletalMeshComponent.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "GameFramework/Character.h"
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
static const FLinearColor Gold(1.f,.43f,.046f);
static const FLinearColor Crystal(.73f,.97f,1.f);
static const FLinearColor Arcane(.37f,.052f,1.f);
static const FLinearColor Violet(.91f,.19f,1.f);
static const FLinearColor Deep(.018f,.002f,.046f);

static void Sound(UObject* Context, USoundBase* Asset, FVector At, float Volume, float Pitch)
{
	if (!Asset) return;
	UGameplayStatics::PlaySoundAtLocation(Context,Asset,At,Volume,Pitch);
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

// Ground and sky share a counter-rotating pair of inscribed stars.
static void Seal(FBatch& Light, FVector Origin, float Radius, float Angle, float Alpha)
{
	if (Alpha <= 0.f) return;
	const FVector X = FVector::ForwardVector, Y = FVector::RightVector, Z = FVector::UpVector;
	Light.Ring(Origin,X,Y,Radius,9.f,Arcane,Violet,Alpha*.42f);
	Light.Ring(Origin,X,Y,Radius*.86f,2.f,Arcane,Crystal,Alpha*.34f);
	Light.Ring(Origin,X,Y,Radius*.48f,5.f,Arcane,Violet,Alpha*.48f);
	for (int32 I = 0; I < 12; ++I)
	{
		const FVector Dir = X.RotateAngleAxis(Angle+I*30,Z);
		const FVector Next = X.RotateAngleAxis(Angle+I*30+120,Z);
		const FVector Tick = X.RotateAngleAxis(-Angle+I*30,Z);
		Line(Light,Origin+Dir*(Radius*.86f),Origin+Next*(Radius*.86f),Z,2.1f,Arcane,Alpha*.42f);
		Line(Light,Origin+Tick*(Radius*.92f),Origin+Tick*Radius,Z,3.f,Crystal,Alpha*.56f);
		Light.Star(Origin+Dir*Radius,Dir*11,Z.Cross(Dir)*4,Violet,Alpha*.62f);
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
		Light.Point(P-Ray*(W*Radius*.23f),Edge,0);
		Light.Point(P-Ray*7,Edge,A*.36f);
		Light.Point(P,Crystal,A*.78f);
		Light.Point(P+Ray*5,Edge,0);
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
	const auto* Target = Other.Body.Get();
	if (!Target) return;
	const bool bMagic = Scene.IsMage();
	const FVector At = Target->GetMesh()->GetSocketLocation(TEXT("spine_04"));
	const bool bRender = FApp::CanEverRender() && Hero->GetNetMode() != NM_DedicatedServer;
	auto Emit = [&](UNiagaraSystem* System, FVector Where, float Size)
	{
		if (!System || !bRender || GhostFeedback::ParticleScale() <= 0.f || Effects.Num() >= 8) return;
		if (auto* Effect = UNiagaraFunctionLibrary::SpawnSystemAtLocation(this,System,Where,
			FRotator::ZeroRotator,FVector::OneVector*Size,true,true,ENCPoolMethod::None))
			Effects.Add(Effect);
	};
	if (Before < 0)
	{
		Sound(this,Profile->ChargeSound,Stage.Origin,.44f,bMagic ? .91f : 1.1f);
		if (bMagic) Emit(Profile->Arcane,Hero->GetMesh()->GetSocketLocation(TEXT("hand_r")),.8f);
	}
	for (int32 Beat : Scene.Beats)
	{
		if (Before >= Beat || Frame < Beat) continue;
		Emit(bMagic ? Profile->Arcane.Get() : Profile->Execution.Get(),At,.73f);
		Sound(this,bMagic ? Profile->ChargeSound.Get() : Profile->BladeSound.Get(),At,.46f,1.13f-Beat*.003f);
	}
	for (const auto& Window : Scene.Swings)
		if (Before < Window.X && Frame >= Window.X)
			Sound(this,Profile->BladeSound,Lead.Body->GetActorLocation(),.72f,Scene.IsBoss() ? .71f : .94f);
	if (Before < Scene.KillFrame && Frame >= Scene.KillFrame)
	{
		Emit(Profile->Execution,KillPoint,Scene.IsBoss() ? 2.f : 1.24f);
		Sound(this,Profile->EndSound,KillPoint,.9f,Scene.IsBoss() ? .72f : .96f);
	}
	if (bRender && Profile->Ink && Profile->Glow) DrawEffects();
}

void UGhostExecutionComponent::DrawEffects()
{
	using namespace GhostJudgment;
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
	if (Scene.IsMage())
	{
		const float Warm = FMath::SmoothStep(0.f,16.f,Frame);
		const float Fade = Warm*(1.f-FMath::SmoothStep(0.f,16.f,K));
		const bool bVoid = Scene.Style == EGhostExecutionStyle::VoidCollapse;
		const float Radius = (bVoid ? 154.f : 127.f)*Size*(.52f+.48f*Warm);
		Seal(Light,Floor,Radius,Frame*(bVoid ? -2.3f : 1.55f),Fade);
		const FVector Hand = Hero->GetMesh()->GetSocketLocation(TEXT("hand_r"));
		Light.Halo(Hand,Side*41,Up*41,Arcane,Fade*.49f);
		if (bVoid)
		{
			const float Collapse = FMath::SmoothStep(-13.f,.1f,K);
			const float Core = (1.f-Collapse)*62.f*Warm;
			Ink.Halo(Origin+Eye*24,Side*Core,Up*Core,Deep,Fade);
			for (int32 I = 0; I < 3; ++I)
			{
				const FVector Tilt = Side.RotateAngleAxis(Frame*4.f+I*60,Eye);
				Light.Ring(Origin,Tilt,Eye.Cross(Tilt)*.42,Core*(1.f+I*.21f),7,Arcane,Violet,Fade*.58f);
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
				for (int32 Beat : Scene.Beats)
				{
					const float Age = Frame-Beat;
					if (Age < 0.f || Age > 9.f) continue;
					const FVector Point = Floor + Stage.Right.RotateAngleAxis(Beat*13.f,Z)*(Radius*.49f);
					Bolt(Light,Point,Eye,1.f-Age/9.f,Frame,Beat);
				}
			}
			else if (K < 0.f)
			{
				for (int32 I = 0; I < 6; ++I)
				{
					const FVector D = Stage.Forward.RotateAngleAxis(I*60+Frame*.78f,Z);
					const FVector Anchor = Floor + D*(Radius*.84f);
					const FVector Chain = (Origin+D*31-Anchor)*Warm;
					Line(Light,Anchor,Anchor+Chain,Eye,7.f,Arcane,Fade*.47f);
					for (int32 J = 0; J < 11; ++J)
					{
						const FVector Link = Anchor + Chain*((J+.5f)/11.f);
						const FVector Long = Chain*.056;
						const FVector Short = Eye.Cross(Long).GetSafeNormal()*(J%2 ? 1.8 : 4.8);
						for (int32 S : {-1,1})
						{
							Line(Light,Link-Long,Link+Short*S,Eye,1.8f,Violet,Fade*.72f);
							Line(Light,Link+Short*S,Link+Long,Eye,1.8f,Crystal,Fade*.48f);
						}
					}
				}
			}
			if (K >= -2.f && K < 10.f) Bolt(Light,Floor,Eye,1.f-FMath::Max(0.f,K)*.1f,Frame,42);
		}
	}
	for (const auto& Sweep : Scene.Swings)
	{
		if (Frame < Sweep.X || Frame > Sweep.Y) continue;
		const FVector Axis = Scene.IsBoss() ? -Z : Stage.Right.RotateAngleAxis(Stage.Side*29.f,Stage.Forward);
		Blade(Ink,Light,Hero->GetActorLocation()+Z*18,Stage.Forward,Axis,
			(Frame-Sweep.X)/(Sweep.Y-Sweep.X),178.f*Size,Scene.IsBoss() ? Ice : Gold);
	}
	if (bKilled && K < 19.f)
	{
		const float T = K/19.f;
		const float Flash = 1.f-FMath::SmoothStep(.03f,.35f,T);
		const float A = FMath::Square(1.f-T);
		const FVector Point = KillPoint + Eye*26;
		const FVector Axis = Side.RotateAngleAxis(Scene.IsMage() ? 71.f : -24.f,Eye);
		const FVector Across = Eye.Cross(Axis);
		const FLinearColor Tint = Scene.IsMage() ? Violet : Scene.IsBoss() ? Ice : Gold;
		Light.Star(Point,Axis*(184*Size),Across*(9*Size),Crystal,Flash);
		Light.Star(Point,Across*(108*Size),Axis*(7*Size),Tint,Flash);
		Light.Halo(Point,Side*(99*Size),Up*(99*Size),Tint,Flash*.57f);
		Light.Ring(Point,Side,Up,161.f*Size*(1.f-A),19.f,Tint,Crystal,A*.36f);
		FRandomStream Random(19);
		const int32 N = FMath::RoundToInt(Density*39*Size);
		for (int32 I = 0; I < N; ++I)
		{
			const FVector D = Side.RotateAngleAxis(Random.FRandRange(0,360),Eye);
			const FVector P = Point + D*(Random.FRandRange(96.f,224.f)*Size*(1.f-A)) - Z*(66*T*T);
			const FVector Width = Eye.Cross(D)*Random.FRandRange(1.5f,5.f);
			Ink.Star(P,D*23,Width*2,Deep,A);
			Light.Star(P,D*18,Width,I%4 ? Tint : Crystal,A*.64f);
		}
	}
	Ink.Apply(Surface,0);
	Light.Apply(Surface,1);
}

void UGhostExecutionComponent::ClearEffects()
{
	for (auto& FX : Effects) if (FX.IsValid()) FX->DeactivateImmediate();
	Effects.Reset();
	if (IsValid(Surface)) Surface->ClearAllMeshSections();
}
