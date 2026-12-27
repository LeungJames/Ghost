#include "Training/GhostGymHUD.h"
#include "Combat/GhostCombatComponent.h"
#include "Feedback/GhostCombatFeedbackComponent.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Training/GhostGymGameMode.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostPoiseComponent.h"
#include "Combat/GhostTargetingComponent.h"
#include "Feedback/GhostClashFeedbackComponent.h"
#include "Characters/GhostBossCharacter.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PawnMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"

namespace GhostHUD
{
	static FString WeaponLabel(const APawn& Player)
	{
		const auto* Combat = Player.FindComponentByClass<UGhostCombatComponent>();
		const auto* Melee = Combat ? Combat->SelectedSet() : nullptr;
		if (!Melee || Melee->DisplayName.IsNone()) return TEXT("KATANA");
		const auto* Source = Combat->CurrentSet();
		const auto* Active = Source ? Source->Find(Combat->CurrentMove()) : nullptr;
		if (Active && Active->Action == EGhostAction::Shoot)
			return Source->DisplayName.ToString() + TEXT("  /  ") + Melee->DisplayName.ToString();
		return Melee->DisplayName.ToString();
	}
}

void AGhostGymHUD::DrawLock(const APawn& Player, float Unit)
{
	const auto* Targeting = Player.FindComponentByClass<UGhostTargetingComponent>();
	const auto* Locked = Targeting ? Targeting->GetLockedTarget() : nullptr;
	if (!Locked) return;
	const FVector Point = Project(UGhostTargetingComponent::AimPoint(*Locked));
	if (Point.Z <= 0.f) return;
	for (const float X : {-1.f, 1.f})
		for (const float Y : {-1.f, 1.f})
		{
			DrawLine(Point.X+X*4*Unit, Point.Y+Y*10*Unit, Point.X+X*10*Unit, Point.Y+Y*4*Unit,
				FLinearColor(0,0,0,.72f), 4.f*Unit);
			DrawLine(Point.X+X*4*Unit, Point.Y+Y*10*Unit, Point.X+X*10*Unit, Point.Y+Y*4*Unit,
				FLinearColor(.65f,1.f,1.f), 1.6f*Unit);
		}
}

void AGhostGymHUD::DrawClash(const APawn& Player, float Unit)
{
	const auto* Clash = Player.FindComponentByClass<UGhostClashFeedbackComponent>();
	const float Alpha = Clash ? Clash->LabelOpacity() : 0.f;
	if (Alpha <= 0.f) return;

	const float Center = Canvas->SizeX * .5f;
	UFont* Font = UEngine::GetMediumFont();
	float SampleW = 0.f, SampleH = 0.f;
	GetTextSize(TEXT("Mg"), SampleW, SampleH, Font);
	auto Label = [&](const FString& Text, float Y, float Size, FLinearColor Color)
	{
		const float Scale = Size * Unit / FMath::Max(SampleH, 1.f);
		float W = 0.f, H = 0.f;
		GetTextSize(Text, W, H, Font, Scale);
		const float Left = Center - W * .5f;
		const float Top = Y * Unit - H * .5f;
		DrawText(Text, FLinearColor(0,0,0,Alpha), Left+Unit, Top+Unit, Font, Scale);
		DrawText(Text, Color, Left, Top, Font, Scale);
		return W * .5f;
	};
	const FLinearColor Gold(1.f,.72f,.25f,Alpha);
	const float Half = Label(TEXT("PERFECT CLASH"), 102.f, 23.f, Gold);
	for (const float Side : {-1.f, 1.f})
	{
		const float X = Center + Side * (Half + Unit * 11.f);
		DrawLine(X, 102.f*Unit, X + Side*32.f*Unit, 102.f*Unit, Gold, 1.2f*Unit);
		DrawLine(X, 102.f*Unit, X + Side*6.f*Unit, 96.f*Unit, Gold, 1.8f*Unit);
	}
	const auto* Combat = Player.FindComponentByClass<UGhostCombatComponent>();
	if (Combat && Combat->CanCounter())
		Label(TEXT("Y / RMB    COUNTER"), 128.f, 16.f, FLinearColor(.8f,.95f,1.f,Alpha));
}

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

	DrawLock(*Player, Unit);
	DrawClash(*Player, Unit);
	const bool bPlayerDown = HealthBar(Player, *GhostHUD::WeaponLabel(*Player), Jade, false);
	const bool bEnemyDown = HealthBar(Enemy, TEXT("BOXER"), Coral, true);
	const TCHAR* Status = bPlayerDown || bEnemyDown ? TEXT("K.O.   /   RESETTING")
		: (Enemy->IsPassive() ? TEXT("TRAINING DUMMY") : TEXT("SPARRING"));
	Rect(Width * .5f - 102.f, 24.f, 204.f, 34.f, Panel);
	Label(Status, Width * .5f, 41.f, FLinearColor::White, .5f);

	struct FHint { const TCHAR* Keys; const TCHAR* Action; };
	const auto* Movement = Player->GetMovementComponent();
	const bool bInAir = Movement && (Movement->IsFalling() || Movement->IsFlying());
	const FHint Hints[] = {
		{ TEXT("LMB / X"), bInAir ? TEXT("Air light") : TEXT("Light") },
		{ TEXT("RMB / Y"), bInAir ? TEXT("Dive") : TEXT("Heavy") },
		{ TEXT("CTRL / B"), bInAir ? TEXT("Air dodge") : TEXT("Dodge") },
		{ TEXT("SPACE / A"), TEXT("Jump") },
		{ TEXT("T / D-PAD LEFT"), TEXT("Toggle AI") }, { TEXT("R / D-PAD RIGHT"), TEXT("Reset") }
	};
	const float Left = Width * .5f - 480.f;
	Rect(Width * .5f - 205.f, Height - 115.f, 410.f, 30.f, Panel);
	Label(TEXT("Q / LB   Swap      F / RT   Shoot      MMB / RS   Lock"), Width * .5f, Height - 100.f, Jade, .5f);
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
			if (const auto* Feedback = Combat->GetOwner()->FindComponentByClass<UGhostCombatFeedbackComponent>())
				DebugCanvas->DisplayDebugManager.DrawString(Feedback->PresentationDebug());
		}
	};
	const auto* Gym = GetWorld()->GetAuthGameMode<AGhostGymGameMode>();
	Describe(PlayerOwner ? PlayerOwner->GetPawn() : nullptr, TEXT("PLAYER"), FColor(94, 246, 203));
	Describe(Gym ? Gym->GetEnemy() : nullptr, TEXT("ENEMY"), FColor(255, 157, 132));
}

void AGhostEclipseHUD::BeginPlay()
{
	Super::BeginPlay();
	if (auto* Gym = GetWorld()->GetAuthGameMode<AGhostGymGameMode>())
	{
		Gym->OnGymReset.AddUObject(this, &AGhostEclipseHUD::ResetDisplay);
	}
	ResetDisplay();
}

void AGhostEclipseHUD::ResetDisplay()
{
	HintStart = GetWorld()->GetTimeSeconds();
	PlayerMeter = {};
	EnemyMeter = {};
}

void AGhostEclipseHUD::FMeter::Update(float Ratio, double Now, float Delta)
{
	if (Ratio < Value) HoldUntil = Now + .25;
	if (Ratio > Value) Trail = Ratio;
	else if (Now >= HoldUntil) Trail = FMath::FInterpConstantTo(Trail, Ratio, Delta, .8f);
	Value = Ratio;
}

void AGhostEclipseHUD::DrawHUD()
{
	if (!Canvas || !PlayerOwner || Canvas->SizeX <= 0 || Canvas->SizeY <= 0) return;
	// Preserve AHUD's bookkeeping and the shared combat debugger without drawing the old gym overlay.
	AHUD::DrawHUD();
	const auto* Gym = GetWorld()->GetAuthGameMode<AGhostGymGameMode>();
	const auto* Enemy = Gym ? Gym->GetEnemy() : nullptr;
	const APawn* Player = PlayerOwner->GetPawn();
	const auto* Health = Player ? Player->FindComponentByClass<UGhostHealthComponent>() : nullptr;
	if (!Enemy || !Health) return;

	const double Now = GetWorld()->GetTimeSeconds();
	if (LastUpdateFrame != GFrameCounter)
	{
		LastUpdateFrame = GFrameCounter;
		if (PlayerOwner->WasInputKeyJustPressed(EKeys::H) || PlayerOwner->WasInputKeyJustPressed(EKeys::Gamepad_DPad_Up))
		{
			Mode = Mode == EMode::Full ? EMode::Compact : Mode == EMode::Compact ? EMode::Hidden : EMode::Full;
			HintStart = Now;
		}
		auto Ratio = [](const UGhostHealthComponent* Stats)
		{
			return FMath::Clamp(Stats->Health / FMath::Max(1.f, Stats->MaxHealth), 0.f, 1.f);
		};
		PlayerMeter.Update(Ratio(Health), Now, GetWorld()->GetDeltaSeconds());
		EnemyMeter.Update(Ratio(Enemy->Health), Now, GetWorld()->GetDeltaSeconds());
	}
	if (Mode == EMode::Hidden) return;

	const bool bFull = Mode == EMode::Full;
	const auto* Boss = Cast<AGhostBossCharacter>(Enemy);
	const float Unit = FMath::Min(Canvas->SizeX / 1280.f, Canvas->SizeY / 720.f);
	const float Width = Canvas->SizeX / Unit;
	const float Height = Canvas->SizeY / Unit;
	const float Center = Width * .5f;
	const FLinearColor Ink(.003f, .006f, .012f, .85f);
	const FLinearColor Ice(.74f, .96f, 1.f);
	const FLinearColor Rose(1.f, .28f, .25f);
	const FLinearColor White(.95f, .97f, 1.f);
	UFont* Font = UEngine::GetMediumFont();
	float SampleW = 0.f, SampleH = 0.f;
	GetTextSize(TEXT("Mg"), SampleW, SampleH, Font);
	auto Label = [&](const FString& Text, float X, float Y, float Size, FLinearColor Color, float Align = 0.f)
	{
		const float Scale = Size * Unit / FMath::Max(1.f, SampleH);
		float W = 0.f, H = 0.f;
		GetTextSize(Text, W, H, Font, Scale);
		const float Left = X * Unit - W * Align;
		const float Top = Y * Unit - H * .5f;
		DrawText(Text, FLinearColor(0.f, 0.f, 0.f, Color.A * .9f), Left + Unit, Top + Unit, Font, Scale);
		DrawText(Text, Color, Left, Top, Font, Scale);
	};
	auto Rect = [&](float X, float Y, float W, float H, FLinearColor Color)
	{
		if (W > 0.f) DrawRect(Color, X * Unit, Y * Unit, W * Unit, H * Unit);
	};
	auto Stroke = [&](float X1, float Y1, float X2, float Y2, FLinearColor Color, float Weight)
	{
		DrawLine(X1 * Unit, Y1 * Unit, X2 * Unit, Y2 * Unit, Color, FMath::Max(1.f, Weight * Unit));
	};

	const float Y = bFull ? 48.f : 28.f;
	const float Length = bFull ? 424.f : 326.f;
	const float Thickness = bFull ? 7.f : 4.f;
	auto Bar = [&](const FMeter& Meter, const UGhostHealthComponent* Stats, bool bRight)
	{
		const float Outer = bRight ? Width - 44.f : 44.f;
		const float Sign = bRight ? -1.f : 1.f;
		const FLinearColor Color = bRight ? FLinearColor(.61f,.025f,.05f) : FLinearColor(.15f,.8f,.94f);
		const FLinearColor Edge = bRight ? Rose : Ice;
		auto Left = [=](float Fraction) { return bRight ? Outer - Length * Fraction : Outer; };
		Rect(Left(1.f) - 2.f, Y - 2.f, Length + 4.f, Thickness + 4.f, Ink);
		Rect(Left(1.f), Y, Length, Thickness, FLinearColor(.06f,.064f,.08f));
		Rect(Left(Meter.Trail), Y, Length * Meter.Trail, Thickness, FLinearColor(1.f,.72f,.39f));
		Rect(Left(Meter.Value), Y, Length * Meter.Value, Thickness, Color);
		Rect(Left(Meter.Value), Y, Length * Meter.Value, 1.5f, Edge);
		if (!bFull) return;

		for (int32 I = 1; I < 4; ++I)
		{
			Rect(Outer + Sign * (I * Length / 4.f), Y, 1.f, Thickness, Ink);
		}
		Stroke(Outer, Y - 7.f, Outer + Sign * 7.f, Y - 22.f, Edge, 3.f);
		Stroke(Outer + Sign * 6.f, Y - 7.f, Outer + Sign * 13.f, Y - 22.f, Color, 1.5f);
		Label(bRight ? (Boss ? TEXT("WARDEN") : TEXT("BOXER")) : GhostHUD::WeaponLabel(*Player), Outer + Sign * 21.f, Y - 15.f, 18.f, White, bRight ? 1.f : 0.f);
		Label(FString::Printf(TEXT("%.0f / %.0f"), Stats->Health, Stats->MaxHealth),
			Outer + Length * Sign, Y - 14.f, 15.f, Edge, bRight ? 0.f : 1.f);
	};
	Bar(PlayerMeter, Health, false);
	Bar(EnemyMeter, Enemy->Health, true);

	DrawLock(*Player, Unit);
	DrawClash(*Player, Unit);
	if (!bFull) Label(GhostHUD::WeaponLabel(*Player), 44.f, Y + 22.f, 14.f, Ice);
	if (Boss)
	{
		const float End = Width - 44.f;
		const float PY = Y + Thickness + 7.f;
		const float PoiseWidth = Boss->Poise->GetRatio() * Length;
		const FLinearColor Gold(1.f,.64f,.19f);
		Rect(End - Length - 2.f, PY - 2.f, Length + 4.f, 9.f, Ink);
		Rect(End - PoiseWidth, PY, PoiseWidth, 5.f, Gold);
		Label(Boss->IsSecondPhase() ? TEXT("PHASE II") : TEXT("PHASE I"), End, PY + 19.f, 14.f, Rose, 1.f);
		Label(Boss->Poise->IsBroken() ? TEXT("STAGGERED") : TEXT("POISE"), End-Length, PY + 19.f, 14.f, Gold);
	}
	const bool bDown = Health->IsDead() || Enemy->Health->IsDead();
	const TCHAR* Status = bDown ? TEXT("K.O.   /   RESETTING")
		: Enemy->IsPassive() ? TEXT("TRAINING DUMMY") : Boss ? TEXT("DUEL") : TEXT("SPARRING");
	const float SY = bFull ? 40.f : 30.f;
	Label(Status, Center, SY, bFull ? 16.f : 14.f, bDown ? Rose : White, .5f);
	if (!bFull) return;
	for (const float Sign : {-1.f, 1.f})
	{
		const FLinearColor Accent = Sign < 0.f ? Ice : Rose;
		Stroke(Center + Sign * 87.f, SY, Center + Sign * 118.f, SY, Accent, 1.f);
		Stroke(Center + Sign * 87.f, SY, Center + Sign * 92.f, SY - 5.f, Accent, 1.f);
	}

	const float Alpha = 1.f - FMath::SmoothStep(4.5f, 5.5f, float(Now - HintStart));
	if (Alpha <= 0.f) return;
	const auto* Movement = Player->GetMovementComponent();
	const bool bAir = Movement && Movement->IsFalling();
	struct FHint { const TCHAR* Key; const TCHAR* Action; };
	const FHint Hints[] = {
		{TEXT("LMB / X"), bAir ? TEXT("Air light") : TEXT("Light")},
		{TEXT("RMB / Y"), bAir ? TEXT("Dive") : TEXT("Heavy")},
		{TEXT("CTRL / B"), bAir ? TEXT("Air dodge") : TEXT("Dodge")},
		{TEXT("SPACE / A"), TEXT("Jump")},
		{TEXT("Q / LB"), TEXT("Swap")},
		{TEXT("F / RT"), TEXT("Shoot")},
		{TEXT("MMB / RS"), TEXT("Lock")},
		{TEXT("T / D-PAD LEFT"), TEXT("Toggle AI")},
		{TEXT("R / D-PAD RIGHT"), TEXT("Reset")},
		{TEXT("H / D-PAD UP"), TEXT("HUD")}
	};
	constexpr float Cell = 119.f;
	constexpr float Strip = Cell * UE_ARRAY_COUNT(Hints);
	const float Left = Center - Strip * .5f;
	Rect(Left, Height - 72.f, Strip, 48.f, FLinearColor(.006f,.009f,.018f,.74f * Alpha));
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Hints); ++Index)
	{
		const float X = Left + Index * Cell;
		if (Index) Rect(X, Height - 61.f, 1.f, 26.f, FLinearColor(.29f,.35f,.41f,.5f * Alpha));
		Label(Hints[Index].Key, X + Cell * .5f, Height - 57.f, 13.f, Ice.CopyWithNewOpacity(Alpha), .5f);
		Label(Hints[Index].Action, X + Cell * .5f, Height - 39.f, 16.f, White.CopyWithNewOpacity(Alpha), .5f);
	}
}
