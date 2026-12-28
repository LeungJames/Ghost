#include "Training/GhostEclipseArena.h"
#include "Training/GhostGymGameMode.h"
#include "Combat/GhostCombatComponent.h"
#include "Feedback/GhostClashFeedbackComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/World.h"
#include "Engine/DirectionalLight.h"
#include "Components/DirectionalLightComponent.h"
#include "EngineUtils.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "GameFramework/PlayerController.h"
#include "Misc/App.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace Eclipse
{
	static TAutoConsoleVariable<int32> MirrorWidth(TEXT("Ghost.Eclipse.MirrorWidth"), 960,
		TEXT("Resolution cap for the reflected view. 0 disables it."));
	const FName PulseNames[] = { TEXT("PulseA"), TEXT("PulseB"), TEXT("PulseC") };
}

AGhostEclipseArena::AGhostEclipseArena()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;
	RippleSettings.Add(TEXT("Fist.Land"), FVector2D(265,.45));
	RippleSettings.Add(TEXT("Fist.Breaker"), FVector2D(185,.32));
	RippleSettings.Add(TEXT("Katana.Air.DiveLand"), FVector2D(300,.45));
	RippleSettings.Add(TEXT("Katana.Ground.Heavy"), FVector2D(200,.35));
	RippleSettings.Add(TEXT("Katana.Ground.Finisher"), FVector2D(150,.28));
	RippleSettings.Add(TEXT("Katana.Ground.Light04"), FVector2D(140,.26));
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Arena")));
	RootComponent->SetMobility(EComponentMobility::Static);

	auto Decorate = [this](UStaticMeshComponent* C)
	{
		C->SetupAttachment(RootComponent);
		C->SetMobility(EComponentMobility::Static);
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetGenerateOverlapEvents(false);
		C->SetCanEverAffectNavigation(false);
		C->SetCastShadow(false);
	};
	Mirror = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("BlackMirror"));
	Decorate(Mirror);
	for (int32 I = 0; I < 4; ++I)
	{
		auto* Wall = CreateDefaultSubobject<UStaticMeshComponent>(*FString::Printf(TEXT("Curtain%d"),I));
		Decorate(Wall);
		Limits.Add(Wall);
	}
	for (const TCHAR* Label : {TEXT("Arch"),TEXT("Rose"),TEXT("Pillar"),TEXT("Gallery"),TEXT("Shards"),TEXT("Seal")})
	{
		auto* Group = CreateDefaultSubobject<UInstancedStaticMeshComponent>(Label);
		Decorate(Group);
		Ruins.Add(Group);
	}
	Embers = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Fireflies"));
	Decorate(Embers);
}

void AGhostEclipseArena::BeginPlay()
{
	Super::BeginPlay();
	// Older Eclipse maps predate explicit forward-light priorities. Use the shadow key for translucency.
	for (TActorIterator<ADirectionalLight> Light(GetWorld()); Light; ++Light)
	{
		auto* Sun = Light->FindComponentByClass<UDirectionalLightComponent>();
		if (Sun && Sun->CastShadows && Sun->ForwardShadingPriority == 0)
			Sun->SetForwardShadingPriority(1);
	}
	Ground = Mirror->CreateDynamicMaterialInstance(0);
	for (auto& C : Limits) Barriers.Add(C->CreateDynamicMaterialInstance(0));
	if (auto* Gym = GetWorld()->GetAuthGameMode<AGhostGymGameMode>())
	{
		HalfExtent = Gym->GetHalfExtent();
		Gym->OnGymReset.AddUObject(this, &AGhostEclipseArena::ClearWaves);
	}
	ClearWaves();
	TrackPlayer(UGameplayStatics::GetPlayerPawn(this, 0));
}

void AGhostEclipseArena::UpdateReflection()
{
	if (!FApp::CanEverRender()) return;
	auto* PC = GetWorld()->GetFirstPlayerController();
	if (!PC || !PC->PlayerCameraManager) return;
	int W=0, H=0;
	PC->GetViewportSize(W,H);
	if (W<=0 || H<=0) return;
	const int Limit=Eclipse::MirrorWidth.GetValueOnGameThread();
	if (Limit<=0)
	{
		if (Reflection)
		{
			Ground->SetTextureParameterValue(TEXT("MirrorMap"),nullptr);
			Reflection->DestroyComponent();
			Reflection=nullptr;
		}
		return;
	}
	// A reflected view also captures translucent blade ribbons and particles,
	// including strokes that have already left the top of the main view.
	const int Width=FMath::Min(W, FMath::Clamp(Limit,128,1920));
	const int Height=FMath::Clamp(FMath::RoundToInt(double(H)*Width/W),1,1920);
	if (!Reflection)
	{
		auto* Target = NewObject<UTextureRenderTarget2D>(this);
		Target->ClearColor = FLinearColor::Black;
		Target->RenderTargetFormat = RTF_RGBA16f;
		Target->InitAutoFormat(Width,Height);
		Reflection = NewObject<USceneCaptureComponent2D>(this);
		Reflection->bCaptureEveryFrame=false;
		Reflection->bCaptureOnMovement=false;
		Reflection->CaptureSource=SCS_SceneColorHDR;
		Reflection->TextureTarget=Target;
		Reflection->HideComponent(Mirror);
		Reflection->HideComponent(Ruins.Last()); // engraved medallion
		Reflection->ShowFlags.SetDynamicShadows(false);
		Reflection->ShowFlags.SetMotionBlur(false);
		Reflection->ShowFlags.SetScreenSpaceReflections(false);
		Reflection->ShowFlags.SetLumenReflections(false);
		Reflection->ShowFlags.SetLumenGlobalIllumination(false);
		Reflection->RegisterComponent();
		Ground->SetTextureParameterValue(TEXT("MirrorMap"),Target);
	}
	auto* Target = Reflection->TextureTarget.Get();
	if (Target->SizeX != Width || Target->SizeY != Height) Target->ResizeTarget(Width,Height);
	const auto& View = PC->PlayerCameraManager->GetCameraCacheView();
	FVector From = View.Location;
	From.Z = 2*Mirror->GetComponentLocation().Z - From.Z;
	Reflection->SetWorldLocationAndRotation(From,FRotator(-View.Rotation.Pitch,View.Rotation.Yaw,-View.Rotation.Roll));
	Reflection->FOVAngle=View.FOV;
	Reflection->CaptureSceneDeferred();
}

void AGhostEclipseArena::Contact(const FGhostHitContext& Hit)
{
	// Elemental fields now supply the surface response. Keep the old circular
	// impulse available for inspecting the original mirror material in isolation.
	static TAutoConsoleVariable<int32> LegacyWaves(TEXT("Ghost.Feedback.LegacyWaves"),0,
		TEXT("Also show the original radial heavy-hit pulses in the Eclipse floor"));
	if (!Ground || Hit.Attacker != Player.Get() || !LegacyWaves.GetValueOnGameThread()) return;
	const auto* Settings = RippleSettings.Find(Hit.MoveID);
	if (!Settings || Settings->X <= 0 || Settings->Y <= 0) return;
	const float Radius = Settings->X, Duration = Settings->Y;
	AddWave(Hit.ImpactPoint, Radius, Duration);
#if !UE_BUILD_SHIPPING
	if (FParse::Param(FCommandLine::Get(), TEXT("GhostBoneLog")))
		UE_LOG(LogTemp,Display,TEXT("GHOST_WAVE %s radius=%.0f frame=%llu"), *Hit.MoveID.ToString(),Radius,GFrameCounter);
#endif
}

void AGhostEclipseArena::AddWave(const FVector& Center, float Radius, float Duration)
{
	if (!Ground || Radius <= 0.f || Duration <= 0.f) return;
	if (Waves.Num() == UE_ARRAY_COUNT(Eclipse::PulseNames)) Waves.RemoveAt(0);
	Waves.Add({Center,Radius,Duration,GetWorld()->GetAudioTimeSeconds()});
}

void AGhostEclipseArena::ClearWaves()
{
	Waves.Reset();
	if (Ground) Ground->SetVectorParameterValue(TEXT("Life"),FLinearColor::Black);
	if (Ground) for (auto Name : Eclipse::PulseNames) Ground->SetVectorParameterValue(Name,FLinearColor::Black);
}

void AGhostEclipseArena::TrackPlayer(APawn* Pawn)
{
	if (Pawn == Player.Get()) return;
	if (Player.IsValid())
	{
		if (auto* Combat = Player->FindComponentByClass<UGhostCombatComponent>())
		{
			Combat->OnNativeContact.RemoveAll(this);
			Combat->OnCombatReset.RemoveDynamic(this, &AGhostEclipseArena::ClearWaves);
		}
		if (auto* Clash = Player->FindComponentByClass<UGhostClashFeedbackComponent>())
			Clash->OnRipple.RemoveAll(this);
	}
	Player = Pawn;
	ClearWaves();
	if (!Pawn) return;
	if (auto* Combat = Pawn->FindComponentByClass<UGhostCombatComponent>())
	{
		Combat->OnNativeContact.AddUObject(this, &AGhostEclipseArena::Contact);
		Combat->OnCombatReset.AddUniqueDynamic(this, &AGhostEclipseArena::ClearWaves);
	}
	if (auto* Clash = Pawn->FindComponentByClass<UGhostClashFeedbackComponent>())
		Clash->OnRipple.AddUObject(this, &AGhostEclipseArena::AddWave);
}

void AGhostEclipseArena::Tick(float Dt)
{
	Super::Tick(Dt);
	auto* Pawn = UGameplayStatics::GetPlayerPawn(this,0);
	TrackPlayer(Pawn);
	if (!Pawn || !Ground) return;
	UpdateReflection();
	const FVector At = Pawn->GetActorLocation();
	const FLinearColor Position(At.X, At.Y, HalfExtent);
	Ground->SetVectorParameterValue(TEXT("Fighter"),Position);
	for (int32 I = 0; I < Barriers.Num(); ++I)
	{
		const double Gap = HalfExtent - (I % 2 ? -1 : 1)*(I < 2 ? At.X : At.Y);
		auto* C = Limits[I].Get();
		if (C->IsVisible() != (Gap < 160)) C->SetVisibility(Gap < 160);
		if (Barriers[I] && Gap < 160) Barriers[I]->SetVectorParameterValue(TEXT("Fighter"),Position);
	}
	if (Waves.IsEmpty()) return;
	const double Clock = GetWorld()->GetAudioTimeSeconds();
	for (auto& Wave : Waves) Wave.Age = float(Clock-Wave.Start);
	Waves.RemoveAll([](const FWave& W){ return W.Age >= W.Duration; });
	FLinearColor Life = FLinearColor::Black;
	for (int32 I=0; I < UE_ARRAY_COUNT(Eclipse::PulseNames); ++I)
	{
		FLinearColor Value = FLinearColor::Black;
		if (Waves.IsValidIndex(I))
		{
			const auto& W = Waves[I];
			Life.Component(I) = 1-W.Age/W.Duration;
			Value = FLinearColor(W.Center.X,W.Center.Y,W.Radius*(1 - FMath::Square(1-W.Age/W.Duration)));
		}
		Ground->SetVectorParameterValue(Eclipse::PulseNames[I],Value);
	}
	Ground->SetVectorParameterValue(TEXT("Life"),Life);
}

void AGhostEclipseArena::EndPlay(EEndPlayReason::Type Reason)
{
	TrackPlayer(nullptr);
	if (auto* Gym=GetWorld()->GetAuthGameMode<AGhostGymGameMode>()) Gym->OnGymReset.RemoveAll(this);
	Super::EndPlay(Reason);
}
