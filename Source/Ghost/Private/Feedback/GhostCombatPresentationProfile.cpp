#include "Feedback/GhostCombatPresentationProfile.h"
#include "Ghost/Ghost.h"
#include "HAL/IConsoleManager.h"
#include "Feedback/GhostWeaponFXComponent.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Sound/SoundBase.h"

namespace GhostFeedback
{
	static TAutoConsoleVariable<int32> Mode(TEXT("Ghost.Feedback.Mode"), 1, TEXT("0 reduced visuals, 1 full presentation"));
	static TAutoConsoleVariable<int32> Blade(TEXT("Ghost.Feedback.Trails"), 1, TEXT("Weapon paths"));
	static TAutoConsoleVariable<int32> Hits(TEXT("Ghost.Feedback.Contact"), 1, TEXT("Contact bursts"));
	static TAutoConsoleVariable<int32> Fields(TEXT("Ghost.Feedback.Ground"), 1, TEXT("Elemental fields and ground residue"));
	static TAutoConsoleVariable<int32> Lamps(TEXT("Ghost.Feedback.Lights"), 1, TEXT("Local FX lights"));
	static TAutoConsoleVariable<int32> Wounds(TEXT("Ghost.Feedback.Attached"), 1, TEXT("Elemental wound layers"));
	static TAutoConsoleVariable<int32> Layers(TEXT("Ghost.Feedback.Audio"), 1, TEXT("Additional elemental sound layers"));
	static TAutoConsoleVariable<float> Camera(TEXT("Ghost.Feedback.CameraScale"), 1.f, TEXT("Camera travel and zoom, 0-2"));
	static TAutoConsoleVariable<float> Shake(TEXT("Ghost.Feedback.ShakeScale"), 1.f, TEXT("Camera shake, 0-2"));
	static TAutoConsoleVariable<int32> Screen(TEXT("Ghost.Feedback.ScreenFX"), 1, TEXT("Impact post processing"));
	static TAutoConsoleVariable<float> Particles(TEXT("Ghost.Feedback.ParticleScale"), 1.f, TEXT("Particle density, 0-2"));
	static TAutoConsoleVariable<float> Stop(TEXT("Ghost.Feedback.HitStopScale"), 1.f, TEXT("Local hit stop, 0-2"));
	static TAutoConsoleVariable<int32> Slow(TEXT("Ghost.Feedback.SlowMotion"), 1, TEXT("Slow motion for finishers and breaks"));
	static TAutoConsoleVariable<float> Rumble(TEXT("Ghost.Feedback.RumbleScale"), 1.f, TEXT("Gamepad feedback, 0-2"));

	static float Read(const TAutoConsoleVariable<float>& Var, float Reduced)
	{
		return FMath::Clamp(Var.GetValueOnGameThread(),0.f,2.f) * (Mode.GetValueOnGameThread() ? 1.f : Reduced);
	}

	bool Full() { return Mode.GetValueOnGameThread() != 0; }
	bool Trails() { return Blade.GetValueOnGameThread() != 0; }
	bool Contact() { return Hits.GetValueOnGameThread() != 0; }
	bool Ground() { return Fields.GetValueOnGameThread() != 0; }
	bool Lights() { return Lamps.GetValueOnGameThread() != 0; }
	bool Attached() { return Wounds.GetValueOnGameThread() != 0; }
	bool Audio() { return Layers.GetValueOnGameThread() != 0; }

	UMaterialInterface* Material(const TCHAR* Name)
	{
		const FString Path = FString::Printf(TEXT("/Game/Combat/FX/Materials/%s.%s"),Name,Name);
		auto* Result = LoadObject<UMaterialInterface>(nullptr,*Path);
		if (!Result)
			UE_LOG(LogGhost,Warning,TEXT("Combat FX material %s is missing; run Ghost.BuildElementFX / Ghost.BuildScreenFX."),*Path);
		return Result;
	}

	UMaterialInterface* Glass()
	{
		// Mesh material slots own the reference from BeginPlay to world teardown.
		static TWeakObjectPtr<UMaterialInterface> Cached;
		if (!Cached.IsValid()) Cached = Material(TEXT("M_GhostPrism"));
		return Cached.Get();
	}

	void PrepareSounds(TMap<FName,TObjectPtr<USoundBase>>& Bank)
	{
		for (const TCHAR* Name : {TEXT("IceFan"), TEXT("IceBreak"), TEXT("Tornado"), TEXT("Land"),
			TEXT("Storm"), TEXT("RiftCut"), TEXT("RiftBurst"), TEXT("MorphIce"), TEXT("MorphFire"),
			TEXT("MorphVoid"), TEXT("Wind")})
		{
			const FString Path = FString::Printf(TEXT("/Game/Combat/Audio/S_FX_%s.S_FX_%s"),Name,Name);
			Bank.Add(FName(Name), LoadObject<USoundBase>(nullptr,*Path));
		}
	}

	void Sound(AActor* Owner, FName ID, FVector At, float Volume, float Pitch)
	{
		if (!IsValid(Owner) || !Audio()) return;
		if (auto* FX = Owner->FindComponentByClass<UGhostWeaponFXComponent>())
			FX->Play(FX->ElementSounds.FindRef(ID),Volume * (Full() ? 1.f : .64f),Pitch,&At);
	}

	float CameraScale() { return Read(Camera,.36f); }
	float ShakeScale() { return Read(Shake,.24f); }
	bool ScreenFX() { return Mode.GetValueOnGameThread() && Screen.GetValueOnGameThread(); }
	float ParticleScale() { return Read(Particles,.48f); }
	float HitStopScale() { return Read(Stop,1.f); }
	bool SlowMotion() { return Slow.GetValueOnGameThread() != 0; }
	float RumbleScale() { return Read(Rumble,.35f); }
}
