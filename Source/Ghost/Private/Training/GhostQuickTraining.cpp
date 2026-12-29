#include "Training/GhostQuickTraining.h"

#include "Training/GhostTrainingComponent.h"
#include "AI/GhostMeleeCombo.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"

TConstArrayView<FGhostPattern> GhostQuick::Patterns(EGhostPartner Partner)
{
	static const FGhostPattern Boxer[] = {
		{ GhostMelee::Fast1, TEXT("单次直拳") },
		{ GhostMelee::Fast1, TEXT("左右二连拳"), false, {GhostMelee::Fast2} },
		{ GhostMelee::Fast1, TEXT("快速三连拳"), false, {GhostMelee::Fast2, GhostMelee::FinishFast} },
		{ GhostMelee::Fast1, TEXT("延迟重拳三连"), false, {GhostMelee::Fast2, GhostMelee::FinishSlow} },
		{ GhostMelee::Fast1, TEXT("连续追击拳"), false, {GhostMelee::Fast2, GhostMelee::Fast1, GhostMelee::FinishFast} }
	};
	static const FGhostPattern Moon[] = {
		{ TEXT("Rival.Probe"), TEXT("探锋") },
		{ TEXT("Rival.Double"), TEXT("流月二连") },
		{ TEXT("Rival.Rush"), TEXT("追影突进") },
		{ TEXT("Rival.Quick"), TEXT("快拔刀") },
		{ TEXT("Rival.Delay"), TEXT("延迟拔刀") },
		{ TEXT("Rival.Feint"), TEXT("虚月"), true },
		{ TEXT("Rival.Triple"), TEXT("月蚀三连"), true },
		{ TEXT("Rival.Mirror"), TEXT("蓝光·镜返"), true },
		{ TEXT("Rival.Fall"), TEXT("红光·落月"), true },
		{ TEXT("Rival.Chase"), TEXT("断月追击"), true },
		{ TEXT("Rival.Shards"), TEXT("碎月四连"), false, {}, EGhostPatternType::Flurry },
		{ TEXT("Rival.Tide"), TEXT("回潮五连"), false, {}, EGhostPatternType::Flurry },
		{ TEXT("Rival.Rain"), TEXT("夜雨七连"), true, {}, EGhostPatternType::Flurry },
		{ TEXT("Rival.Mirage"), TEXT("镜花六连"), true, {}, EGhostPatternType::Flurry },
		{ TEXT("Rival.Stream"), TEXT("流光九连"), true, {}, EGhostPatternType::Flurry },
		{ TEXT("Rival.Eclipse"), TEXT("月蚀终式"), true, {}, EGhostPatternType::Eclipse },
		{ TEXT("Rival.Crescent"), TEXT("弦月") },
		{ TEXT("Rival.Twins"), TEXT("双弦") },
		{ TEXT("Rival.Surge"), TEXT("月潮"), true },
		{ TEXT("Rival.Tempest"), TEXT("踏月追风"), true, {}, EGhostPatternType::Mixed }
	};
	if (Partner == EGhostPartner::Rival) return Moon;
	return Boxer;
}

bool GhostQuick::SupportsTailVariant(FName Move)
{
	for (const auto& Pattern : Patterns(EGhostPartner::Rival))
		if (Pattern.Move == Move) return Pattern.Type == EGhostPatternType::Flurry;
	return false;
}

bool FGhostQuickTrainingSettings::IsDefault() const
{
	return !IsRival() && Behavior == EGhostBehavior::Duel && !bInfinite &&
		Attack == EGhostIntensity::Normal && Defense == EGhostIntensity::Normal && Pursuit == EGhostIntensity::Normal;
}

void FGhostQuickTrainingSettings::Normalize()
{
	if (!IsRival()) Stage = EGhostStage::Auto;
	const auto List = GhostQuick::Patterns(Partner);
	if (!List.IsValidIndex(Pattern) || (Stage == EGhostStage::First && List[Pattern].bLate)) Pattern = 0;
	if (Behavior == EGhostBehavior::Fixed && List[Pattern].bLate) Stage = EGhostStage::Second;
	if (Attack == EGhostIntensity::Off) Attack = EGhostIntensity::Normal;
	if (Behavior == EGhostBehavior::Defense && Defense == EGhostIntensity::Off) Defense = EGhostIntensity::Normal;
}

float FGhostQuickTrainingSettings::RecoveryScale() const
{
	return Attack == EGhostIntensity::High ? .6f : Attack == EGhostIntensity::Low ? 1.6f : 1.f;
}

float FGhostQuickTrainingSettings::GuardWeight() const
{
	if (Behavior != EGhostBehavior::Duel && Behavior != EGhostBehavior::Defense) return 0.f;
	if (Defense == EGhostIntensity::Off) return 0.f;
	return Defense == EGhostIntensity::High ? 1.65f : Defense == EGhostIntensity::Low ? .45f : 1.f;
}

FName FGhostQuickTrainingSettings::FixedMove() const
{
	const auto List = GhostQuick::Patterns(Partner);
	return Behavior == EGhostBehavior::Fixed && List.IsValidIndex(Pattern) ? List[Pattern].Move : NAME_None;
}

FName FGhostQuickTrainingSettings::FixedPunch(int32 Completed) const
{
	const auto List = GhostQuick::Patterns(Partner);
	if (Behavior != EGhostBehavior::Fixed || IsRival() || !List.IsValidIndex(Pattern)) return NAME_None;
	const auto& Links = List[Pattern].FollowUps;
	return Links.IsValidIndex(Completed-1) ? Links[Completed-1] : NAME_None;
}

static const UGhostTrainingComponent* GetTrainingSession(const UWorld* World)
{
	const auto* PC = World ? World->GetFirstPlayerController() : nullptr;
	const APawn* Pawn = PC ? PC->GetPawn() : nullptr;
	return Pawn ? Pawn->FindComponentByClass<UGhostTrainingComponent>() : nullptr;
}

bool GhostQuick::Drilling(const UWorld* World)
{
	const auto* Lab = GetTrainingSession(World);
	return Lab && Lab->IsDrilling();
}

const FGhostQuickTrainingSettings* GhostQuick::Active(const UWorld* World)
{
	const auto* Lab = GetTrainingSession(World);
	return Lab && Lab->SupportsQuick() && !Lab->IsActive() ? &Lab->QuickSettings() : nullptr;
}

bool GhostQuick::Assisted(const UWorld* World)
{
	const auto* Settings = Active(World);
	return Settings && !Settings->IsDefault();
}

bool GhostQuick::Unlimited(const UWorld* World)
{
	const auto* Settings = Active(World);
	return Settings && Settings->bInfinite;
}
