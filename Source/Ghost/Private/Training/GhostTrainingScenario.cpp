#include "Training/GhostTrainingScenario.h"

#include "Characters/GhostBossCharacter.h"
#include "Characters/GhostHordeFighter.h"
#include "Characters/GhostRivalCharacter.h"

UGhostTrainingScenario::UGhostTrainingScenario()
{
	using Lesson = EGhostLesson;
	Drills.SetNum(3);
	auto Define = [this](Lesson Slot, const TCHAR* Label, UClass* Enemy, const TCHAR* Move, float Gap, const TCHAR* Cue)
	{
		auto& Row = Drills[int32(Slot)];
		Row.Label = Label;
		Row.Opponent = Enemy;
		Row.Move = Move;
		Row.Gap = Gap;
		Row.Cue = Cue;
	};
	auto* Rival = AGhostRivalCharacter::StaticClass();
	Define(Lesson::Clash, TEXT("瞬时拼刀"), AGhostEnemyCharacter::StaticClass(), TEXT("Enemy.Punch"), 108.f,
		TEXT("迎向来拳，接触前 150 ms 轻击或重击"));
	Define(Lesson::Riposte, TEXT("架刀反击"), Rival, TEXT("Rival.ReturnL"), 140.f,
		TEXT("观察反斩，拼刀后可用重击反击"));
	Define(Lesson::Timing, TEXT("快慢拔刀"), Rival, TEXT("Rival.Delay"), 230.f,
		TEXT("看刀鞘和肩膀，拔刀时迎击"));
}
