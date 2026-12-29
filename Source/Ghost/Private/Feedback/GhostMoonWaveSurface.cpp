#include "Combat/GhostCombatProjectile.h"
#include "GhostSurfaceBatch.h"

void AGhostCombatProjectile::DrawWave() const
{
	using GhostSlash::FBatch;
	FBatch Light, Body;
	const FVector Forward = Incoming();
	const FVector Side = FVector::UpVector.Cross(Forward).GetSafeNormal(UE_SMALL_NUMBER,FVector::RightVector);
	const FVector Up = Forward.Cross(Side);
	const FLinearColor Ink(.006f,.008f,.018f);
	const FLinearColor Edge = bPlayer ? FLinearColor(1.f,.54f,.065f) : FLinearColor(.55f,.71f,.9f);
	const FLinearColor Core = bPlayer ? FLinearColor(1.f,.93f,.67f) : FLinearColor(.96f,.99f,1.f);
	const FLinearColor Trail = bPlayer ? ReturnTint : FLinearColor(.27f,.36f,.5f);
	const float Width = Hit.Radius;
	const float Direction = Window%2 ? -1.f : 1.f;
	const float Power = Hit.Cut == EGhostCutRole::HeavyWave ? 1.4f : 1.f;
	const float Stretch = FMath::Min(Width, float(FVector::Dist(Center,Origin)));
	// The two faces meet at a razor-thin edge. A transverse strip keeps its
	// silhouette visible to a head-on camera as well as from the sides.
	auto Lip = [&](float S)
	{
		return Center + Side*(Width*S) - Forward*(Stretch*.28f*S*S)
			+ Up*(Direction*13.f*S-7.f*(1.f-S*S));
	};
	for (int32 I=0; I<=40; ++I)
	{
		const float S = I/20.f-1.f;
		const float A = 1.f-S*S;
		const FVector P = Lip(S);
		const FVector Length = Forward*(Stretch*A);
		const FVector Lift = Up*(Power*A);
		const float Ripple = FMath::Sin(S*22.f+Age*38.f);
		Body.Point(P-Length*(.79f+.11f*Ripple)+Lift*15.,Ink,0.f);
		Body.Point(P-Length*.29f+Lift*11.,Ink,.85f*A);
		Body.Point(P-Length*.06f,Ink,.98f*A);
		Body.Point(P+Lift*(-9.)-Length*.17f,Ink,.57f*A);
		Body.Point(P+Lift*(-15.)-Length*.54f,Ink,0.f);
		Light.Point(P-Length*.54f+Lift*(11.f+Ripple),Trail,0.f);
		Light.Point(P-Length*.21f+Lift*5.,Trail,.19f*A);
		Light.Point(P-Length*.06f+Lift*2.,Edge,.49f*A);
		Light.Point(P,Core,.98f);
		Light.Point(P-Lift*3.,Edge,.48f);
		Light.Point(P-Length*.28f-Lift*10.,Trail,0.f);
		if (I) { Body.Bridge(5); Light.Bridge(6); }
	}
	// Stable seeds per launch avoid flickering shards as the projectile flies.
	const int32 Count = FMath::RoundToInt(Power*28.f*FMath::Clamp(GhostFeedback::ParticleScale(),0.f,2.f));
	FRandomStream Rand(int32(Serial*53u + uint32(Window)*29u));
	for (int32 I=0; I<Count; ++I)
	{
		const float S = Rand.FRandRange(-.95f,.95f);
		const float T = FMath::Frac(Age*5.f+Rand.FRand());
		const FVector At = Lip(S) - Forward*(Stretch*T*.91f) + Up*(T*Rand.FRandRange(-34.f,35.f));
		const FVector Ray = Forward*Rand.FRandRange(3.f,14.f)+Side*S*3.;
		Light.Star(At,Ray,Up*1.36, I%3 ? Edge : Trail,1.f-T);
	}
	const FVector P = Lip(0.f);
	Light.Halo(P,Side*Width*.61f,Up*Width*.20f,Edge,.32f);
	Light.Star(P,Up*Power*11.f,Side*Power*4.f,Core,.94f);
	Body.Apply(Surface,1);
	Light.Apply(Surface,0);
}
