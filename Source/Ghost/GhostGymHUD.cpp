#include "GhostGymHUD.h"
#include "GhostCombatComponent.h"
#include "GhostEnemyCharacter.h"
#include "GhostGymGameMode.h"
#include "GhostHealthComponent.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PawnMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"

void AGhostGymHUD::DrawHUD()
{
	Super::DrawHUD();
	const auto* Gym = GetWorld()->GetAuthGameMode<AGhostGymGameMode>();
	const AGhostEnemyCharacter* Enemy = Gym ? Gym->GetEnemy() : nullptr;
	const APawn* Player = PlayerOwner ? PlayerOwner->GetPawn() : nullptr;
	if (!Canvas || !Player || !Enemy || Canvas->SizeX <= 0 || Canvas->SizeY <= 0)
	{
		return;
	}

	// Keep the bars at the edges of wide viewports and the command strip centered.
	const float Unit = FMath::Min(Canvas->SizeX / 1280.f, Canvas->SizeY / 720.f);
	const float Width = Canvas->SizeX / Unit;
	const float Height = Canvas->SizeY / Unit;
	const FLinearColor Panel(.008f, .014f, .023f, .88f);
	const FLinearColor Jade(.13f, .89f, .7f);
	const FLinearColor Coral(1.f, .27f, .15f);
	const FLinearColor Muted(.64f, .72f, .8f);
	UFont* Font = UEngine::GetMediumFont();
	float SampleWidth = 0.f, SampleHeight = 0.f;
	GetTextSize(TEXT("Mg"), SampleWidth, SampleHeight, Font);
	const float FontScale = 18.f * Unit / FMath::Max(1.f, SampleHeight);
	auto Rect = [&](float X, float Y, float W, float H, FLinearColor Color)
	{
		DrawRect(Color, X * Unit, Y * Unit, W * Unit, H * Unit);
	};
	auto Label = [&](const FString& Text, float X, float Y, FLinearColor Color, float Align = 0.f)
	{
		float W = 0.f, H = 0.f;
		GetTextSize(Text, W, H, Font, FontScale);
		DrawText(Text, Color, X * Unit - W * Align, Y * Unit - H * .5f, Font, FontScale);
	};
	auto HealthBar = [&](const AActor* Fighter, const TCHAR* RoleText, FLinearColor Accent, bool bRight)
	{
		const auto* Stats = Fighter->FindComponentByClass<UGhostHealthComponent>();
		if (!Stats)
		{
			return false;
		}
		const float Ratio = FMath::Clamp(Stats->Health / FMath::Max(1.f, Stats->MaxHealth), 0.f, 1.f);
		const float X = bRight ? Width - 452.f : 32.f;
		Rect(X, 24.f, 420.f, 52.f, Panel);
		Rect(X + (bRight ? 416.f : 0.f), 24.f, 4.f, 52.f, Accent);
		Label(RoleText, X + (bRight ? 404.f : 16.f), 41.f, Accent, bRight ? 1.f : 0.f);
		const FString HealthText = FString::Printf(TEXT("%.0f / %.0f"), Stats->Health, Stats->MaxHealth);
		Label(HealthText, X + (bRight ? 16.f : 404.f), 41.f, FLinearColor::White, bRight ? 0.f : 1.f);
		Rect(X + 16.f, 57.f, 388.f, 8.f, FLinearColor(.075f, .09f, .11f));
		Rect(X + 16.f + (bRight ? 388.f * (1.f - Ratio) : 0.f), 57.f, 388.f * Ratio, 8.f, Accent);
		for (int32 I = 1; I < 4; ++I)
		{
			Rect(X + 15.f + I * 97.f, 57.f, 2.f, 8.f, Panel);
		}
		return Stats->IsDead();
	};

	const bool bPlayerDown = HealthBar(Player, TEXT("KATANA"), Jade, false);
	const bool bEnemyDown = HealthBar(Enemy, TEXT("BOXER"), Coral, true);
	const TCHAR* Status = bPlayerDown || bEnemyDown ? TEXT("K.O.   /   RESETTING")
		: (Enemy->IsPassive() ? TEXT("TRAINING DUMMY") : TEXT("SPARRING"));
	Rect(Width * .5f - 102.f, 24.f, 204.f, 34.f, Panel);
	Label(Status, Width * .5f, 41.f, FLinearColor::White, .5f);

	struct FHint { const TCHAR* Keys; const TCHAR* Action; };
	const auto* Movement = Player->GetMovementComponent();
	const bool bInAir = Movement && (Movement->IsFalling() || Movement->IsFlying());
	const FHint Hints[] = {
		{ TEXT("LMB / X"), bInAir ? TEXT("Air slash") : TEXT("Light") },
		{ TEXT("RMB / Y"), bInAir ? TEXT("Dive") : TEXT("Heavy") },
		{ TEXT("CTRL / B"), bInAir ? TEXT("Air dodge") : TEXT("Dodge") },
		{ TEXT("SPACE / A"), TEXT("Jump") },
		{ TEXT("T / D-PAD LEFT"), TEXT("Toggle AI") }, { TEXT("R / D-PAD RIGHT"), TEXT("Reset") }
	};
	const float Left = Width * .5f - 480.f;
	Rect(Left, Height - 78.f, 960.f, 54.f, Panel);
	for (int32 I = 0; I < UE_ARRAY_COUNT(Hints); ++I)
	{
		const float X = Left + I * 160.f;
		if (I > 0)
		{
			Rect(X, Height - 69.f, 1.f, 36.f, FLinearColor(.14f, .18f, .22f));
		}
		Label(Hints[I].Keys, X + 80.f, Height - 61.f, I < 4 ? Jade : Muted, .5f);
		Label(Hints[I].Action, X + 80.f, Height - 41.f, FLinearColor::White, .5f);
	}
}

void AGhostGymHUD::ShowDebugInfo(float& YL, float& YPos)
{
	Super::ShowDebugInfo(YL, YPos);
	if (!DebugCanvas || !ShouldDisplayDebug(TEXT("GhostCombat")))
	{
		return;
	}
	auto Describe = [&](const AActor* Fighter, const TCHAR* RoleText, FColor Color)
	{
		const auto* Combat = Fighter ? Fighter->FindComponentByClass<UGhostCombatComponent>() : nullptr;
		if (Combat)
		{
			DebugCanvas->DisplayDebugManager.SetDrawColor(Color);
			DebugCanvas->DisplayDebugManager.DrawString(FString::Printf(TEXT("%s   %s"), RoleText, *Combat->DebugString()));
		}
	};
	const auto* Gym = GetWorld()->GetAuthGameMode<AGhostGymGameMode>();
	Describe(PlayerOwner ? PlayerOwner->GetPawn() : nullptr, TEXT("PLAYER"), FColor(94, 246, 203));
	Describe(Gym ? Gym->GetEnemy() : nullptr, TEXT("ENEMY"), FColor(255, 157, 132));
}
