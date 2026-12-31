#include "Training/GhostGymHUD.h"
#include "Training/GhostEncoreComponent.h"
#include "AI/GhostHordeDirector.h"
#include "Combat/GhostThreat.h"
#include "Combat/GhostWoundComponent.h"
#include "Characters/GhostHordeFighter.h"
#include "Combat/GhostPartyComponent.h"
#include "Combat/GhostOrbitBladeComponent.h"
#include "Combat/GhostBriarComponent.h"
#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostEquipmentComponent.h"
#include "Combat/GhostGrappleComponent.h"
#include "Feedback/GhostCombatFeedbackComponent.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Training/GhostGymGameMode.h"
#include "Training/GhostLabPanel.h"
#include "Training/GhostQuickTraining.h"
#include "Training/GhostTrainingComponent.h"
#include "Characters/GhostRivalCharacter.h"
#include "Combat/GhostGuardComponent.h"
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
	struct FHint { const TCHAR* Keys; const TCHAR* Action; };

	static const TCHAR* DuelStatus(const FGhostQuickTrainingSettings* Settings, const TCHAR* Fallback)
	{
		if (Settings)
			switch (Settings->Behavior)
			{
			case EGhostBehavior::Dummy: return TEXT("TRAINING DUMMY");
			case EGhostBehavior::Defense: return TEXT("DEFENSE ONLY");
			case EGhostBehavior::Offense: return TEXT("OFFENSE ONLY");
			case EGhostBehavior::Fixed: return TEXT("FIXED ATTACK");
			default: break;
			}
		return Fallback;
	}

	static FString HealthValue(const UGhostHealthComponent& Stats, bool bInfinite)
	{
		return FString::Printf(TEXT("%.0f / %.0f%s"),Stats.Health,Stats.MaxHealth,bInfinite ? TEXT("   ∞") : TEXT(""));
	}

	struct FMeleeMeter
	{
		float Fill;
		FLinearColor Color;
		const TCHAR* Label;
		explicit FMeleeMeter(const UGhostCombatComponent& Combat)
		{
			const float Left = Combat.PressureLeft();
			Fill = Left > 0.f ? FMath::Min(1.f,Left / 1.5f) : Combat.EnemyPoiseRatio();
			Color = Left > .35f ? FLinearColor(.18f,.95f,.82f) :
				Left > 0.f ? FLinearColor(1.f,.29f,.1f) : FLinearColor(1.f,.69f,.21f);
			Label = Left > .35f ? TEXT("BREAK") : Left > 0.f ? TEXT("RECOVERING") :
				Combat.HasAttackArmor() ? TEXT("ARMOR") : TEXT("POISE");
		}
	};

	static const TCHAR* LightHint(const APawn& Player, bool bAir)
	{
		if (!bAir) return TEXT("Light");
		const auto* Combat = Player.FindComponentByClass<UGhostCombatComponent>();
		return Combat && Combat->InAirDescent() ? TEXT("Falling light") : TEXT("Air light");
	}

	static FString WeaponLabel(const APawn& Player)
	{
		const auto* Combat = Player.FindComponentByClass<UGhostCombatComponent>();
		const auto* Melee = Combat ? Combat->SelectedSet() : nullptr;
		if (!Melee || Melee->DisplayName.IsNone()) return TEXT("KATANA");
		const auto* Source = Combat->CurrentSet();
		const auto* Active = Source ? Source->Find(Combat->CurrentMove()) : nullptr;
		if (Active && Source != Melee && Active->Action == EGhostAction::Shoot)
			return Source->DisplayName.ToString() + TEXT("  /  ") + Melee->DisplayName.ToString();
		return Melee->DisplayName.ToString();
	}

	/**
	 * The single command strip of the training HUDs. Both the gym and the eclipse
	 * overlay read this table so a rebound key never leaves one layout behind.
	 */
	static TArray<FHint> Hints(const APawn& Player)
	{
		const auto* Movement = Player.GetMovementComponent();
		const bool bAir = Movement && (Movement->IsFalling() || Movement->IsFlying());
		const auto* Team = Player.FindComponentByClass<UGhostPartyComponent>();
		const bool bCasting = Team && Team->IsMage();
		const bool bQuick = GhostQuick::Active(Player.GetWorld()) != nullptr;
		TArray<FHint> Entries = {
			{ TEXT("LMB / X"), LightHint(Player, bAir) },
			{ TEXT("RMB / Y"), bAir ? TEXT("Dive") : TEXT("Heavy") },
			{ TEXT("R-SHIFT / LB"), TEXT("Guard") },
			{ TEXT("L-SHIFT / RB"), bAir ? TEXT("Air dodge") : TEXT("Dodge") },
			{ TEXT("CTRL / LT"), TEXT("Launch") },
			{ TEXT("F / RT"), bCasting ? TEXT("Missile") : TEXT("Shoot") },
			{ TEXT("WHEEL / D-PAD"), TEXT("Swap") },
			{ TEXT("MMB / RS"), TEXT("Lock") },
			{ TEXT("T / VIEW"), TEXT("Toggle AI") },
			bQuick ? FHint{ TEXT("P / START"), TEXT("Training") } : FHint{ TEXT("R / MENU"), TEXT("Reset") }
		};
		if (!bCasting) Entries.Insert(FHint{ TEXT("V / B"), TEXT("Chase") }, 4);
		if (!bAir) Entries.Insert(FHint{ TEXT("HOLD DODGE"), TEXT("Sprint") }, 4);
		return Entries;
	}
}

void AGhostGymHUD::CycleMode(int32 Direction)
{
	Mode = EMode((int32(Mode) + (Direction < 0 ? 2 : 1)) % 3);
}

void AGhostGymHUD::ToggleTrainingOverlay()
{
	if (Mode == EMode::Hidden)
		CycleMode(LastVisibleMode == EMode::Full ? 1 : -1);
	else
	{
		LastVisibleMode = Mode;
		CycleMode(Mode == EMode::Full ? -1 : 1);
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

void AGhostGymHUD::DrawParty(const APawn& Player, float Unit, float Left, float Top)
{
	if (const auto* Encore = Player.FindComponentByClass<UGhostEncoreComponent>())
		Encore->Draw(*Canvas,Unit);
	const auto* Party = Player.FindComponentByClass<UGhostPartyComponent>();
	if (!Party) return;
	const float Center = Canvas->SizeX * .5f / Unit;
	const FLinearColor Ice(.48f,.89f,1.f), Violet(.84f,.58f,1.f), Amber(1.f,.79f,.28f);
	const FLinearColor Ink(.005f,.009f,.017f,.75f);
	UFont* Font = UEngine::GetMediumFont();
	float W = 0.f, H = 0.f;
	GetTextSize(TEXT("Mg"), W,H,Font);
	const float FontHeight = FMath::Max(1.f,H);
	auto Label = [&](const FString& Text, float X, float Y, float Size, FLinearColor Color, float Align = 0.f)
	{
		const float Scale = Size * Unit / FontHeight;
		GetTextSize(Text, W,H,Font,Scale);
		const float PX = X*Unit - W*Align, PY = Y*Unit - H*.5f;
		DrawText(Text,Ink.CopyWithNewOpacity(Color.A),PX+Unit,PY+Unit,Font,Scale);
		DrawText(Text,Color,PX,PY,Font,Scale);
	};
	const bool bMage = Party->IsMage();
	const float Wait = Party->Cooldown();
	const auto* Briar = Player.FindComponentByClass<UGhostBriarComponent>();
	const FLinearColor Jade(.12f,1.f,.4f);
	const FLinearColor Active = Briar && Briar->Equipped() ? Jade : bMage ? Violet : Ice;
	const FLinearColor Standby = bMage ? Ice : Violet;
	DrawRect(Ink,Left*Unit,Top*Unit,326.f*Unit,23.f*Unit);
	DrawRect(Active,Left*Unit,Top*Unit,3.f*Unit,23.f*Unit);
	Label(bMage ? TEXT("MAGE") : TEXT("SWORDSMAN"),Left+10,Top+11,15,Active);
	Label(TEXT("E / D-PAD UP"),Left+104,Top+11,12,FLinearColor::White);
	Label(bMage ? TEXT("SWORDSMAN") : TEXT("MAGE"),Left+200,Top+11,14,Standby);
	const FString Ready = Party->IsSwitching() ? FString(TEXT("...")) :
		Wait > .01f ? FString::Printf(TEXT("%.1fs"),Wait) : FString(TEXT("READY"));
	Label(Ready,Left+318,Top+11,13,Wait > .01f ? FLinearColor::White : Standby,1);
	if (bMage)
	{
		const auto* Blades = Player.FindComponentByClass<UGhostOrbitBladeComponent>();
		if (Blades && Blades->HasAnchor())
		{
			const float LeftSeconds = Blades->TimeLeft();
			DrawRect(Ink,Left*Unit,(Top+26.f)*Unit,194.f*Unit,22.f*Unit);
			Label(TEXT("RMB / Y    Recall"), Left+10,Top+37,14,Violet);
			Label(FString::Printf(TEXT("%.1fs"),LeftSeconds), Left+186,Top+37,14,LeftSeconds<.5f ? Amber : Violet,1);
		}
	}
	if (Briar && Briar->Count())
	{
		DrawRect(Ink,Left*Unit,(Top+51.f)*Unit,236.f*Unit,22.f*Unit);
		Label(Briar->Count() == 2 ? TEXT("VINE  II") : TEXT("SEED  I"),Left+10,Top+62,14,Jade);
		const TCHAR* Hint = Briar->Equipped() ? Briar->Count()==1 ? TEXT("MOVE + X") : TEXT("RMB / Y") : TEXT("RECALL");
		Label(Hint,Left+106,Top+62,13,FLinearColor::White);
		Label(FString::Printf(TEXT("%.1fs"),Briar->Remaining()),Left+227,Top+62,14,Jade,1);
	}
	if (!bMage)
	{
		const auto* Chain = Player.FindComponentByClass<UGhostGrappleComponent>();
		const bool bAir = Player.GetMovementComponent()->IsFalling();
		if (Chain)
		{
			const FString State = Chain->IsDeflected() ? TEXT("BLOCKED") : Chain->IsReelingSelf() ? TEXT("CHASE") :
				Chain->Pulling() ? TEXT("PULL") : bAir ? (Chain->AirSpent() ? TEXT("SPENT") : TEXT("AIR")) :
				Chain->Cooldown() > .01f ? FString::Printf(TEXT("%.1fs"),Chain->Cooldown()) : TEXT("READY");
			Label(TEXT("V / B   HAND   ")+State+TEXT("    BACK + V / B   PULL"), Left+7.f, Top+40.f, 13.f, Ice);
		}
	}
	const auto* Targeting = Player.FindComponentByClass<UGhostTargetingComponent>();
	const auto* Gym = GetWorld()->GetAuthGameMode<AGhostGymGameMode>();
	const auto* Focus = Targeting && Targeting->GetLockedTarget() ? Targeting->GetLockedTarget() :
		(Gym && !Gym->IsHorde() ? Gym->GetEnemy() : nullptr);
	if (const auto* Wounds = Focus ? Focus->FindComponentByClass<UGhostWoundComponent>() : nullptr;
		Wounds && Wounds->Stacks())
	{
		const float End = Canvas->SizeX / Unit - 44.f;
		const float Y = Top+46.f;
		const FLinearColor Edge(1,.032f,.054f);
		DrawRect(Ink,(End-121.f)*Unit,(Y-11.f)*Unit,121.f*Unit,23.f*Unit);
		Label(TEXT("WOUND"),End-113.f,Y,14.f,FLinearColor(1.f,.68f,.65f));
		for (int I=0; I<3; ++I)
		{
			const float X = End-46.f+I*15.f;
			const auto Color = I<Wounds->Stacks() ? Edge : FLinearColor(.19f,.09f,.09f);
			DrawLine(X*Unit,(Y+6.f)*Unit,(X+7.f)*Unit,(Y-6.f)*Unit,Color,4.f*Unit);
		}
		DrawRect(Edge,(End-121.f)*Unit,(Y+11.f)*Unit,Wounds->Remaining()*121.f*Unit,2.f*Unit);
	}
	const auto* Rack = Player.FindComponentByClass<UGhostEquipmentComponent>();
	if (Rack && Rack->WheelAlpha() > 0.f)
	{
		const float A = Rack->WheelAlpha();
		const float Y = Canvas->SizeY / Unit - 182.f;
		const int32 Count = Rack->SlotCount();
		for (int32 Slot = Count > 2 ? -1 : 0; Slot <= 1; ++Slot)
		{
			const auto* Set = Rack->Neighbor(Slot);
			if (!Set) continue;
			const float X = Left + 105.f + Slot * 71.f;
			const float CY = Y + FMath::Abs(Slot)*27.f;
			const float S = Slot ? .66f : 1.f;
			const FName Id = Set->DisplayName;
			const bool bFist = Set->GroundLight == TEXT("Fist.JabL");
			const FLinearColor Hue = Set->bBriar ? Jade : bMage ? Violet : Id == TEXT("AXE") ? FLinearColor(1,.07f,.11f) : bFist ? Amber : Ice;
			const FLinearColor Edge = Hue.CopyWithNewOpacity(A*(Slot ? .65f : 1.f));
			auto Line = [&](float DX, float DY, float EX, float EY, float Weight)
			{
				DrawLine((X+DX*S)*Unit,(CY+DY*S)*Unit,(X+EX*S)*Unit,(CY+EY*S)*Unit,Edge,Weight*S*Unit);
			};
			for (int32 I=-32; I<=32; ++I)
			{
				const float L = (33.f-FMath::Abs(I))*S;
				DrawRect(Ink.CopyWithNewOpacity(A*.88f),(X-L)*Unit,(CY+I*S)*Unit,2*L*Unit,S*Unit+1);
			}
			for (float Side : {-1.f,1.f})
			{
				Line(Side*34,0,0,-34,1.5f);
				Line(Side*34,0,0,34,1.5f);
			}
			if (bFist)
			{
				for (int I=0; I<4; ++I) Line(-10+7*I,-9+FMath::Abs(I-1)*2,-10+7*I,2,5);
				Line(-11,5,10,5,4); Line(-8,11,7,11,4);
			}
			else if (Set->bBriar)
			{
				for (int I=0; I<12; ++I)
				{
					const float P = I*UE_PI/6.f;
					Line(13*FMath::Cos(P),13*FMath::Sin(P),13*FMath::Cos(P+UE_PI/6),13*FMath::Sin(P+UE_PI/6),2.f);
					if (I%3==0) Line(10*FMath::Cos(P),10*FMath::Sin(P),18*FMath::Cos(P+.18),18*FMath::Sin(P+.18),2.f);
				}
				Line(-3,5,3,-5,4);
			}
			else if (Set->OrbitProfile)
			{
				for (float Side : {-1.f,1.f})
				{
					Line(Side*10,-15,Side*5,3,4);
					Line(Side*5,3,-Side*4,14,2);
				}
			}
			else
			{
				Line(-13,14,12,-14,3);
				if (Id == TEXT("AXE"))
				{
					Line(0,-14,14,0,6); Line(14,0,10,8,3); Line(-4,-17,1,-14,3);
				}
				else if (bMage) { Line(4,-12,9,-17,5); Line(12,-6,17,-11,5); }
				else { Line(-13,1,0,12,3); Line(-5,5,6,-11,2); }
			}
			if (!Slot)
			{
				Label(Id.IsNone() ? TEXT("KATANA") : Id.ToString(), X, CY+53, 15, Edge,.5f);
				if (Rack->HasQueuedChange()) Label(TEXT("QUEUED"),X,CY-49,12,Amber.CopyWithNewOpacity(A),.5f);
			}
		}
	}
	const float Age = Party->AssistAge();
	if (Age >= 0.f && Age < 1.f)
	{
		const float Fade = 1.f - FMath::SmoothStep(.64f,1.f,Age);
		Label(TEXT("PERFECT ASSIST"),Center,76.f,21.f,Amber.CopyWithNewOpacity(Fade),.5f);
	}
	const auto* Execution = Player.FindComponentByClass<UGhostExecutionComponent>();
	if (!Execution || Execution->IsExecuting() || !Gym) return;
	for (AGhostEnemyCharacter* Enemy : Gym->GetEnemies())
	{
		if (!UGhostExecutionComponent::Eligible(Enemy)) continue;
		FVector At = Enemy->GetActorLocation();
		At.Z += Enemy->GetSimpleCollisionHalfHeight() + 40.f;
		FVector2D P;
		if (!PlayerOwner->ProjectWorldLocationToScreen(At,P) || !PlayerOwner->LineOfSightTo(Enemy)) continue;
		for (float Side : {-1.f,1.f})
		{
			DrawLine(P.X-7*Unit,P.Y,P.X,P.Y+9*Unit*Side,Amber,2.2f*Unit);
			DrawLine(P.X+7*Unit,P.Y,P.X,P.Y+9*Unit*Side,Amber,2.2f*Unit);
		}
	}
	if (auto* Victim = Execution->Candidate())
		{
			const FVector Mark = Project(UGhostTargetingComponent::AimPoint(*Victim));
			const float X = Mark.Z > 0. ? FMath::Clamp(float(Mark.X)/Unit,87.f,Center*2-87.f) : Center;
			const float Y = Mark.Z > 0. ? FMath::Clamp(float(Mark.Y)/Unit+42.f,152.f,Canvas->SizeY/Unit-145.f) : 152.f;
			DrawRect(Ink,(X-76)*Unit,(Y-12)*Unit,152*Unit,24*Unit);
			Label(TEXT("C / D-PAD DOWN   EXECUTE"),X,Y,16,Amber,.5f);
		}
}

void AGhostGymHUD::DrawClash(const APawn& Player, float Unit)
{
	const auto* Clash = Player.FindComponentByClass<UGhostClashFeedbackComponent>();
	if (!Clash) return;
	const auto* Combat = Player.FindComponentByClass<UGhostCombatComponent>();
	const auto* Guard = Player.FindComponentByClass<UGhostGuardComponent>();
	const double Real = GetWorld()->GetAudioTimeSeconds();
	const bool bBroken = Guard && Guard->IsBroken();
	if (Combat && Combat->IsCounterShifting())
	{
		ShiftSeenAt = Real;
		bRedShift = Combat->IsRedCounterShift();
	}
	// A cancelled or reset transfer cannot advertise a counter. The blue
	// parry that started it is the same event, not a second banner to show.
	const bool bShiftEvent = ShiftSeenAt >= 0. && ShiftSeenAt >= Clash->LastParryTime();
	const bool bShift = bShiftEvent && !bBroken && Real - ShiftSeenAt < .34 && Combat &&
		(Combat->IsCounterShifting() || Combat->CanCounter());
	if (bShiftEvent && !bShift && !bBroken) return;
	const float ParryAge = float(Real - (bShift ? ShiftSeenAt : Clash->LastParryTime()));
	const auto Cut = Clash->LastParryRole();
	const bool bRapid = !bShift && (Cut == EGhostCutRole::Rapid || Cut == EGhostCutRole::Accent);
	const bool bReflection = !bShift && (Cut == EGhostCutRole::Wave || Cut == EGhostCutRole::HeavyWave);
	const bool bTail = Cut == EGhostCutRole::Finisher || Cut == EGhostCutRole::HeavyFinisher;
	const float Duration = bShift ? .34f : bRapid ? .18f : bReflection ? .32f : bTail ? .69f : .59f;
	const bool bParry = !bBroken && ParryAge < Duration && Combat && !Combat->IsStunned();
	const float Alpha = bBroken ? 1.f-FMath::SmoothStep(.56f,.96f,float(Real-Clash->LastBreakTime())) :
		bParry ? 1.f-FMath::SmoothStep(Duration*.75f,Duration,ParryAge) : 0.f;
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
	const FLinearColor Accent = bBroken ? FLinearColor(1.f,.19f,.16f,Alpha) :
		bShift ? (bRedShift ? FLinearColor(1.f,.26f,.12f,Alpha) : FLinearColor(.15f,.8f,1.f,Alpha)) :
		bRapid ? FLinearColor(.78f,.89f,1.f,Alpha) : FLinearColor(1.f,.76f,.32f,Alpha);
	const TCHAR* Title = bBroken ? TEXT("GUARD BREAK") : bRapid ? TEXT("DEFLECT") :
		bShift ? (bRedShift ? TEXT("RED COUNTER") : TEXT("BLUE COUNTER")) :
		bReflection ? TEXT("WAVE REFLECT") : bTail ? TEXT("FINAL PARRY") : TEXT("PERFECT PARRY");
	const float Half = Label(Title, 102.f, !bBroken && bRapid ? 16.f : 23.f, Accent);
	for (const float Side : {-1.f, 1.f})
	{
		const float X = Center + Side * (Half + Unit * 11.f);
		DrawLine(X, 102.f*Unit, X + Side*32.f*Unit, 102.f*Unit, Accent, 1.2f*Unit);
		DrawLine(X, 102.f*Unit, X + Side*6.f*Unit, 96.f*Unit, Accent, 1.8f*Unit);
	}
	if (!bBroken && !bRapid && !bReflection && Combat && Combat->CanCounter())
		Label(bShift ? TEXT("X / LMB   LIGHT      Y / RMB   HEAVY") : TEXT("Y / RMB    COUNTER"),
			128.f, 16.f, FLinearColor(.8f,.95f,1.f,Alpha));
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

	if (const auto* Lab = Player->FindComponentByClass<UGhostLabPanel>(); Lab && (Lab->Open() || Mode != EMode::Hidden))
	{
		Lab->Paint(*Canvas);
		if (Lab->Open()) return;
	}
	if (Mode == EMode::Hidden) return;
	const bool bFull = Mode == EMode::Full;
	// Keep the bars at the edges of wide viewports and the command strip centered.
	const float Unit = FMath::Min(Canvas->SizeX / 1280.f, Canvas->SizeY / 720.f);
	const float Width = Canvas->SizeX / Unit;
	const float Height = Canvas->SizeY / Unit;
	const FLinearColor Panel(.008f, .014f, .023f, .88f);
	const FLinearColor Jade(.13f, .89f, .7f);
	const FLinearColor Coral(1.f, .27f, .15f);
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
	const auto* Quick = GhostQuick::Active(GetWorld());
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
		const FString HealthText = GhostHUD::HealthValue(*Stats,Quick && Quick->bInfinite);
		Label(HealthText, X + (bRight ? 16.f : 404.f), 41.f, FLinearColor::White, bRight ? 0.f : 1.f);
		Rect(X + 16.f, 57.f, 388.f, 8.f, FLinearColor(.075f, .09f, .11f));
		Rect(X + 16.f + (bRight ? 388.f * (1.f - Ratio) : 0.f), 57.f, 388.f * Ratio, 8.f, Accent);
		for (int32 I = 1; I < 4; ++I)
		{
			Rect(X + 15.f + I * 97.f, 57.f, 2.f, 8.f, Panel);
		}
		return Stats->IsDead();
	};

	if (UGhostExecutionComponent::Occupied(Player)) return;
	if (bFull)
	{
		DrawLock(*Player, Unit);
		DrawClash(*Player, Unit);
		DrawParty(*Player, Unit, 32.f, 81.f);
	}
	const bool bPlayerDown = HealthBar(Player, *GhostHUD::WeaponLabel(*Player), Jade, false);
	const auto* Practice = Player->FindComponentByClass<UGhostTrainingComponent>();
	const TCHAR* Opponent = Enemy->IsA<AGhostRivalCharacter>() ? TEXT("WANING MOON") :
		Enemy->IsA<AGhostBossCharacter>() ? TEXT("WARDEN") :
		Enemy->IsA<AGhostRangedEnemyCharacter>() ? TEXT("PYROMANCER") : TEXT("BOXER");
	const bool bEnemyDown = HealthBar(Enemy, Opponent, Coral, true);
	if (!bEnemyDown && Enemy->Combat->UsesMeleePoise())
	{
		const GhostHUD::FMeleeMeter Meter(*Enemy->Combat);
		Rect(Width-436.f,69.f,388.f,3.f,FLinearColor(.1f,.11f,.14f));
		Rect(Width-48.f-388.f*Meter.Fill,69.f,388.f*Meter.Fill,3.f,Meter.Color);
		Label(Meter.Label,Width-48.f,91.f,Meter.Color,1.f);
	}
	if (const auto* Rival = Cast<AGhostRivalCharacter>(Enemy); Rival && !bEnemyDown)
	{
		const auto* Guard = Rival->Guard.Get();
		const float Fill = Guard->GetRatio()*388.f;
		const FLinearColor Color = Guard->IsBroken() ? Coral : Guard->IsGuarding() ? FLinearColor::White : FLinearColor(.64f,.84f,1.f);
		Rect(Width-436.f,69.f,388.f,3.f,FLinearColor(.1f,.11f,.14f));
		Rect(Width-48.f-Fill,69.f,Fill,3.f,Color);
		Label(Rival->IsSecondPhase() ? TEXT("PHASE II") : TEXT("PHASE I"),Width-48.f,91.f,Coral,1.f);
		Label(Guard->IsBroken() ? TEXT("GUARD BREAK") : Guard->IsGuarding() ? TEXT("GUARDING") : TEXT("POSTURE"),Width-436.f,91.f,Color);
	}
	const TCHAR* Status = bPlayerDown || bEnemyDown ? TEXT("K.O.   /   RESETTING")
		: Practice && Practice->IsActive() ? TEXT("COMBAT LAB")
		: GhostHUD::DuelStatus(Quick, Enemy->IsPassive() ? TEXT("TRAINING DUMMY") : TEXT("SPARRING"));
	Rect(Width * .5f - 102.f, 24.f, 204.f, 34.f, Panel);
	Label(Status, Width * .5f, 41.f, FLinearColor::White, .5f);
	if (!bFull) return;

	// The same strip as the eclipse overlay, so one key table drives both layouts.
	const TArray<GhostHUD::FHint> Hints = GhostHUD::Hints(*Player);
	const float Cell = FMath::Min(108.f, (Width - 24.f) / Hints.Num());
	const float Strip = Cell * Hints.Num();
	const float Left = Width * .5f - Strip * .5f;
	Rect(Left, Height - 72.f, Strip, 48.f, Panel);
	for (int32 I = 0; I < Hints.Num(); ++I)
	{
		const float X = Left + I * Cell;
		if (I > 0)
		{
			Rect(X, Height - 61.f, 1.f, 26.f, FLinearColor(.29f, .35f, .41f));
		}
		Label(Hints[I].Keys, X + Cell * .5f, Height - 57.f, Jade, .5f);
		Label(Hints[I].Action, X + Cell * .5f, Height - 39.f, FLinearColor::White, .5f);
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
	if (Gym)
		for (const auto& Enemy : Gym->GetEnemies())
			if (IsValid(Enemy)) Describe(Enemy.Get(), *Enemy->GetName(), FColor(255, 157, 132));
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

void AGhostEclipseHUD::CycleMode(int32 Direction)
{
	Super::CycleMode(Direction);
	HintStart = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.;
}

void AGhostEclipseHUD::FMeter::Update(float Ratio, double Now, float Delta)
{
	if (Ratio < Value) HoldUntil = Now + .25;
	if (Ratio > Value) Trail = Ratio;
	else if (Now >= HoldUntil) Trail = FMath::FInterpConstantTo(Trail, Ratio, Delta, .8f);
	Value = Ratio;
}

void AGhostEclipseHUD::DrawFormation(const AGhostGymGameMode& Gym, const APawn& Hero, float Unit)
{
	const auto* Targeting = Hero.FindComponentByClass<UGhostTargetingComponent>();
	const auto* Locked = Targeting ? Targeting->GetLockedTarget() : nullptr;
	const FVector2D View(Canvas->SizeX/Unit,Canvas->SizeY/Unit);
	const FLinearColor Ink(.003f,.006f,.012f,.93f), Ice(.52f,.94f,1.f);
	FVector Eye;
	FRotator Rotation;
	PlayerOwner->GetPlayerViewPoint(Eye,Rotation);
	TArray<FVector2D,TInlineAllocator<5>> Markers;
	for (const auto& Member : Gym.GetEnemies())
	{
		if (!IsValid(Member) || Member->Health->IsDead() || Member->IsHidden()) continue;
		const bool bLocked = Locked == Member.Get();
		const bool bCaster = Member->IsA<AGhostRangedEnemyCharacter>();
		const FVector Head = Member->GetActorLocation() + FVector::UpVector*(Member->GetSimpleCollisionHalfHeight()+23.);
		const FVector Clip = Project(Head);
		float Progress = 0.f;
		const bool bWinding = UGhostHordeDirector::Telegraph(*Member, Progress);
		FLinearColor Danger(1.f,.41f,.04f);
		if (bWinding && Member->Combat->CurrentSet())
		{
			if (const auto* Move = Member->Combat->CurrentSet()->Find(Member->Combat->CurrentMove()))
			{
				const int32 Index = FGhostThreat::Warning(*Move,Member->Combat->GetFrame(),Progress);
				if (Index != INDEX_NONE)
					Danger = Move->Hits[Index].Threat == EGhostThreatType::Blue ?
						FLinearColor(.055f,.52f,1.f) : FLinearColor(1.f,.022f,.074f);
			}
		}
		float X = Clip.X / Unit, Y = Clip.Y / Unit;
		if (Clip.Z <= 0. || X < 6.f || X > View.X-6.f || Y < 0.f || Y > View.Y)
		{
			if (!bWinding) continue;
			// Screen-space direction remains meaningful when the attacker is behind the camera.
			const FVector Local = Rotation.UnrotateVector(UGhostTargetingComponent::AimPoint(*Member)-Eye);
			FVector2D D(Local.Y, Local.X <= 0. ? FMath::Abs(Local.X)*.6 : -Local.Z);
			if (!D.Normalize()) D = FVector2D(0,1);
			const FVector2D Side(-D.Y,D.X);
			const double Scale = FMath::Min((View.X*.5-34.) / FMath::Max(.001,FMath::Abs(D.X)),
				(View.Y*.5-93.) / FMath::Max(.001,FMath::Abs(D.Y)));
			const FVector2D Tip = View*.5 + D*Scale;
			for (float Sign : {-1.f,1.f})
			{
				const FVector2D Wing = Tip-D*15.+Side*(10.*Sign);
				DrawLine(Tip.X*Unit,Tip.Y*Unit,Wing.X*Unit,Wing.Y*Unit,Ink,7.f*Unit);
				DrawLine(Tip.X*Unit,Tip.Y*Unit,Wing.X*Unit,Wing.Y*Unit,Danger,(2.f+Progress*3.f)*Unit);
			}
			continue;
		}
		const float Length = bLocked ? 100.f : 73.f;
		X = FMath::Clamp(X,Length*.5f+6.f,float(View.X)-Length*.5f-6.f);
		Y = FMath::Clamp(Y,118.f,float(View.Y)-86.f);
		// Stagger nearby labels vertically, preserving their horizontal attachment.
		const bool bUp = Y > View.Y*.5;
		while (Markers.ContainsByPredicate([&](const FVector2D& P){return FMath::Abs(P.X-X)<104. && FMath::Abs(P.Y-Y)<19.;}))
			Y += bUp ? -20.f : 20.f;
		Markers.Add(FVector2D(X,Y));
		const float Ratio = FMath::Clamp(Member->Health->Health / FMath::Max(Member->Health->MaxHealth,1.f),0.f,1.f);
		const float L = X-Length*.5f;
		const FLinearColor Fill = bCaster ? FLinearColor(1.f,.31f,.05f) : FLinearColor(.87f,.053f,.077f);
		if (bLocked) DrawRect(Ice,(L-3)*Unit,(Y-3)*Unit,(Length+6)*Unit,11*Unit);
		DrawRect(Ink,(L-2)*Unit,(Y-2)*Unit,(Length+4)*Unit,9*Unit);
		DrawRect(Fill,L*Unit,Y*Unit,Length*Ratio*Unit,5*Unit);
		if (Member->Combat->UsesMeleePoise() && (bLocked || Member->Combat->IsMeleeBroken() || Member->Combat->EnemyPoiseRatio() < 1.f))
		{
			const GhostHUD::FMeleeMeter Meter(*Member->Combat);
			DrawRect(Ink,(L-1)*Unit,(Y+7)*Unit,(Length+2)*Unit,5*Unit);
			DrawRect(Meter.Color,L*Unit,(Y+8)*Unit,Length*Meter.Fill*Unit,3*Unit);
		}
		if (bWinding)
		{
			DrawRect(Ink,(L-1)*Unit,(Y-10)*Unit,(Length+2)*Unit,5*Unit);
			DrawRect(Danger,L*Unit,(Y-9)*Unit,Length*Progress*Unit,3*Unit);
		}
	}
}

void AGhostEclipseHUD::DrawHUD()
{
	if (!Canvas || !PlayerOwner || Canvas->SizeX <= 0 || Canvas->SizeY <= 0) return;
	// Preserve AHUD's bookkeeping and the shared combat debugger without drawing the old gym overlay.
	AHUD::DrawHUD();
	const auto* Gym = GetWorld()->GetAuthGameMode<AGhostGymGameMode>();
	const auto* Enemy = Gym ? Gym->GetEnemy() : nullptr;
	const APawn* Player = PlayerOwner->GetPawn();
	if (Player && Gym && !Gym->IsHorde())
		if (const auto* Targeting = Player->FindComponentByClass<UGhostTargetingComponent>())
			if (const auto* Focus = Cast<AGhostEnemyCharacter>(Targeting->GetLockedTarget())) Enemy = Focus;
	const auto* Health = Player ? Player->FindComponentByClass<UGhostHealthComponent>() : nullptr;
	if (!Enemy || !Health) return;

	const double Now = GetWorld()->GetTimeSeconds();
	if (LastUpdateFrame != GFrameCounter)
	{
		LastUpdateFrame = GFrameCounter;
		auto Ratio = [](const UGhostHealthComponent* Stats)
		{
			return FMath::Clamp(Stats->Health / FMath::Max(1.f, Stats->MaxHealth), 0.f, 1.f);
		};
		PlayerMeter.Update(Ratio(Health), Now, GetWorld()->GetDeltaSeconds());
		EnemyMeter.Update(Ratio(Enemy->Health), Now, GetWorld()->GetDeltaSeconds());
	}
	if (const auto* Lab = Player->FindComponentByClass<UGhostLabPanel>(); Lab && Lab->Open())
	{
		Lab->Paint(*Canvas);
		return;
	}
	if (Mode == EMode::Hidden) return;
	if (const auto* Lab = Player->FindComponentByClass<UGhostLabPanel>()) Lab->Paint(*Canvas);

	const bool bFull = Mode == EMode::Full;
	const auto* Boss = Cast<AGhostBossCharacter>(Enemy);
	const auto* Rival = Cast<AGhostRivalCharacter>(Enemy);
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
	const auto* Quick = GhostQuick::Active(GetWorld());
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
		if (!bFull)
		{
			if (Quick && Quick->bInfinite) Label(TEXT("∞"), Outer + Sign*(Length + 15.f), Y + 2.f, 18.f, Edge, .5f);
			return;
		}

		for (int32 I = 1; I < 4; ++I)
		{
			Rect(Outer + Sign * (I * Length / 4.f), Y, 1.f, Thickness, Ink);
		}
		Stroke(Outer, Y - 7.f, Outer + Sign * 7.f, Y - 22.f, Edge, 3.f);
		Stroke(Outer + Sign * 6.f, Y - 7.f, Outer + Sign * 13.f, Y - 22.f, Color, 1.5f);
		Label(bRight ? (Boss ? TEXT("WARDEN") : Rival ? TEXT("WANING MOON") : Enemy->IsA<AGhostRangedEnemyCharacter>() ? TEXT("PYROMANCER") : TEXT("BOXER")) : GhostHUD::WeaponLabel(*Player), Outer + Sign * 21.f, Y - 15.f, 18.f, White, bRight ? 1.f : 0.f);
		Label(GhostHUD::HealthValue(*Stats,Quick && Quick->bInfinite),
			Outer + Length * Sign, Y - 14.f, 15.f, Edge, bRight ? 0.f : 1.f);
	};
	Bar(PlayerMeter, Health, false);
	// The hero's own stance. It only appears once a block has spent posture.
	if (const auto* Guard = Player->FindComponentByClass<UGhostGuardComponent>())
	{
		const float Ratio = Guard->GetRatio();
		if (Ratio < 1.f || Guard->IsGuarding())
		{
			Rect(44.f, Y + Thickness + 3.f, Length, 3.f, Ink);
			Rect(44.f, Y + Thickness + 3.f, Length * Ratio, 3.f,
				Guard->IsBroken() ? Rose : Guard->IsGuarding() ? White : Ice);
			if (Guard->IsBroken())
			{
				const auto* Clash = Player->FindComponentByClass<UGhostClashFeedbackComponent>();
				const float T = Clash ? FMath::Clamp(float(GetWorld()->GetAudioTimeSeconds()-Clash->LastBreakTime())/.44f,0.f,1.f) : 1.f;
				for (int32 I=0; I<14 && T<1.f; ++I)
				{
					const float X = 44.f + (I + (I-6.5f)*.09f*T)*Length/14.f;
					const float Drop = T*T*(6.f+3.f*(I%5)) - T*(3.f+(I*5)%9);
					Rect(X,Y+Thickness+3.f+Drop,Length/14.f-2.f,3.f,FLinearColor(1.f,.17f,.12f,1.f-T));
				}
			}
		}
	}
	if (Gym->IsHorde())
	{
		Label(FString::Printf(TEXT("WAVE   %02d / 02"),Gym->GetWave()),Width-44.f,Y-8.f,bFull ? 20.f : 16.f,White,1.f);
		Label(FString::Printf(TEXT("%02d   REMAINING"),Gym->AliveCount()),Width-44.f,Y+13.f,15.f,Rose,1.f);
		if (!UGhostExecutionComponent::Occupied(Player)) DrawFormation(*Gym,*Player,Unit);
	}
	else Bar(EnemyMeter, Enemy->Health, true);

	if (UGhostExecutionComponent::Occupied(Player)) return;
	DrawLock(*Player, Unit);
	DrawClash(*Player, Unit);
	DrawParty(*Player, Unit, 44.f, bFull ? Y+14.f : Y+36.f);
	if (!bFull) Label(GhostHUD::WeaponLabel(*Player), 44.f, Y + 22.f, 14.f, Ice);
	if (!Gym->IsHorde() && Enemy->Combat->UsesMeleePoise() && !Enemy->Health->IsDead())
	{
		const GhostHUD::FMeleeMeter Meter(*Enemy->Combat);
		const float End = Width-44.f, PY = Y+Thickness+7.f;
		Rect(End-Length-2.f,PY-2.f,Length+4.f,9.f,Ink);
		Rect(End-Length*Meter.Fill,PY,Length*Meter.Fill,5.f,Meter.Color);
		Label(Meter.Label,End,PY+19.f,14.f,Meter.Color,1.f);
	}
	if (Rival)
	{
		const float End = Width-44.f, PY = Y + Thickness+7.f;
		const auto* Guard = Rival->Guard.Get();
		const float Fill = Guard->GetRatio()*Length;
		Rect(End-Length-2.f,PY-2.f,Length+4.f,9.f,Ink);
		Rect(End-Length,PY,Length,5.f,FLinearColor(.06f,.064f,.08f));
		Rect(End-Fill,PY,Fill,5.f,Guard->IsGuarding() ? White : FLinearColor(.38f,.48f,.63f));
		Label(Rival->IsSecondPhase() ? TEXT("PHASE II") : TEXT("PHASE I"),End,PY+19.f,14.f,Rose,1.f);
		Label(Guard->IsBroken() ? TEXT("GUARD BREAK") : Guard->IsGuarding() ? TEXT("GUARDING") : TEXT("POSTURE"),
			End-Length,PY+19.f,14.f,Guard->IsBroken() ? Rose : Ice);
	}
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
	const bool bDown = Health->IsDead() || Gym->AliveCount() == 0;
	const auto* Practice = Player->FindComponentByClass<UGhostTrainingComponent>();
	const TCHAR* Status = Gym->BetweenWaves() ? TEXT("NEXT WAVE") : bDown ? TEXT("K.O.   /   RESETTING")
		: Practice && Practice->IsActive() ? TEXT("COMBAT LAB")
		: GhostHUD::DuelStatus(Quick, Gym->IsPassive() ? TEXT("TRAINING DUMMY") : Gym->IsHorde() ? TEXT("HORDE") : (Boss || Rival) ? TEXT("DUEL") : TEXT("SPARRING"));
	const float SY = bFull ? 40.f : 30.f;
	Label(Status, Center, SY, bFull ? 16.f : 14.f, bDown ? Rose : White, .5f);
	if (!bFull || (Practice && Practice->IsDrilling())) return;
	for (const float Sign : {-1.f, 1.f})
	{
		const FLinearColor Accent = Sign < 0.f ? Ice : Rose;
		Stroke(Center + Sign * 87.f, SY, Center + Sign * 118.f, SY, Accent, 1.f);
		Stroke(Center + Sign * 87.f, SY, Center + Sign * 92.f, SY - 5.f, Accent, 1.f);
	}

	const float Alpha = 1.f - FMath::SmoothStep(4.5f, 5.5f, float(Now - HintStart));
	if (Alpha <= 0.f) return;
	if (Gym->IsHorde())
		Label(TEXT("ALT + WHEEL / RS LEFT + RIGHT     Cycle target"), Center, Height - 90.f, 15.f, Ice.CopyWithNewOpacity(Alpha), .5f);
	const TArray<GhostHUD::FHint> Hints = GhostHUD::Hints(*Player);
	const float Cell = FMath::Min(108.f, (Width - 24.f) / Hints.Num());
	const float Strip = Cell * Hints.Num();
	const float Left = Center - Strip * .5f;
	Rect(Left, Height - 72.f, Strip, 48.f, FLinearColor(.006f,.009f,.018f,.74f * Alpha));
	for (int32 Index = 0; Index < Hints.Num(); ++Index)
	{
		const float X = Left + Index * Cell;
		if (Index) Rect(X, Height - 61.f, 1.f, 26.f, FLinearColor(.29f,.35f,.41f,.5f * Alpha));
		Label(Hints[Index].Keys, X + Cell * .5f, Height - 57.f, 13.f, Ice.CopyWithNewOpacity(Alpha), .5f);
		Label(Hints[Index].Action, X + Cell * .5f, Height - 39.f, 16.f, White.CopyWithNewOpacity(Alpha), .5f);
	}
}
