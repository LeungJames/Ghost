#include "Training/GhostTrainingScenario.h"

#include "Characters/GhostBossCharacter.h"
#include "Characters/GhostHordeFighter.h"
#include "Characters/GhostRivalCharacter.h"

UGhostTrainingScenario::UGhostTrainingScenario()
{
	using Lesson = EGhostLesson;
	Drills.SetNum(int32(Lesson::Count));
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
	Define(Lesson::Clash, TEXT("瞬时格挡"), AGhostEnemyCharacter::StaticClass(), TEXT("Enemy.Punch"), 108.f,
		TEXT("迎向来拳，接触前 150 ms 按右 Shift / LB 格挡"));
	Define(Lesson::Riposte, TEXT("架刀反击"), Rival, TEXT("Rival.ReturnL"), 140.f,
		TEXT("观察反斩，弹反后可用 Y 反击"));
	Define(Lesson::Timing, TEXT("快慢拔刀"), Rival, TEXT("Rival.Delay"), 230.f,
		TEXT("看刀鞘和肩膀，拔刀时按右 Shift / LB 弹反"));
	Define(Lesson::Feint, TEXT("虚招识别"), Rival, TEXT("Rival.Feint"), 230.f,
		TEXT("不要追第一拍，侧步后再按右 Shift / LB 格挡"));
	Define(Lesson::Blue, TEXT("蓝光 · 镜返"), Rival, TEXT("Rival.Mirror"), 370.f,
		TEXT("蓝光突刺，用右 Shift / LB 格挡或完美换人"));
	Define(Lesson::Red, TEXT("红光 · 落月"), Rival, TEXT("Rival.Fall"), 330.f,
		TEXT("等到下劈前按左 Shift / RB 完美闪避"));
	Define(Lesson::Sweep, TEXT("横扫接砸地"), AGhostBossCharacter::StaticClass(), TEXT("Boss.SwingAndSlam"), 225.f,
		TEXT("右 Shift / LB 挡横扫，左 Shift / RB 闪避砸地"));
	Define(Lesson::Reflect, TEXT("魔弹反射"), AGhostRangedEnemyCharacter::StaticClass(), TEXT("Enemy.Mage.Bolt"), 825.f,
		TEXT("迎向魔弹，接触前 150 ms 换人"));
	Define(Lesson::HoldTail, TEXT("碎月 · 守住再弹"), Rival, TEXT("Rival.Shards"), 130.f,
		TEXT("按住防御接前三刀，尾刀前松开再按右 Shift / LB"));
	Define(Lesson::AllParries, TEXT("回潮 · 逐刀弹反"), Rival, TEXT("Rival.Tide"), 125.f,
		TEXT("五刀都要弹反，每一刀都要松开再按防御"));
	Define(Lesson::Mirage, TEXT("镜花 · 虚招辨速"), Rival, TEXT("Rival.Mirage"), 135.f,
		TEXT("守住前五刀，识破假收刀，辨别快慢后弹反尾刀"));
	Define(Lesson::WaveVolley, TEXT("月潮 · 四连反射"), Rival, TEXT("Rival.Surge"), 720.f,
		TEXT("弹反或完美换人反射四道剑气，确保回击命中残月"));
	Define(Lesson::WaveRush, TEXT("踏月 · 剑气接突进"), Rival, TEXT("Rival.Tempest"), 580.f,
		TEXT("反射两道剑气，防住追斩，等延迟尾刀再弹反"));
}
