#include "Feedback/GhostCombatPresentationProfile.h"
#include "HAL/IConsoleManager.h"

namespace GhostFeedback
{
	static TAutoConsoleVariable<int32> Mode(TEXT("Ghost.Feedback.Mode"), 1, TEXT("0 reduced visuals, 1 full presentation"));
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

	float CameraScale() { return Read(Camera,.36f); }
	float ShakeScale() { return Read(Shake,.24f); }
	bool ScreenFX() { return Mode.GetValueOnGameThread() && Screen.GetValueOnGameThread(); }
	float ParticleScale() { return Read(Particles,.48f); }
	float HitStopScale() { return Read(Stop,1.f); }
	bool SlowMotion() { return Slow.GetValueOnGameThread() != 0; }
	float RumbleScale() { return Read(Rumble,.35f); }
}
