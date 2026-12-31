#include "Training/GhostLabPanel.h"
#include "Training/GhostTrainingComponent.h"
#include "Training/GhostCombatRecorder.h"
#include "Training/GhostGymGameMode.h"
#include "Training/GhostGymHUD.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostGrappleComponent.h"
#include "Combat/GhostThreat.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Engine/Canvas.h"
#include "CanvasItem.h"
#include "GlobalRenderResources.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Engine/World.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"

namespace GhostLabUI
{
using C = FLinearColor;
const C Dark(.006f,.009f,.018f,.969f), Panel(.016f,.024f,.039f), White(.88f,.93f,1.f);
const C Blue(.18f,.83f,.91f), Red(1.f,.17f,.19f), Dim(.39f,.48f,.61f), Gold(1.f,.65f,.24f);

// The recorder stores logical commands, independent of which device supplied the edge.
static FString InputLabel(FName Key)
{
	if (Key == TEXT("SHIFT")) return TEXT("左 Shift / RB");
	if (Key == TEXT("LB")) return TEXT("右 Shift / LB");
	return Key.ToString();
}

FString Name(FName ID)
{
	static const TMap<FName,FString> Names {
		{"Rival.Probe",TEXT("探锋")},{"Rival.Double",TEXT("流月二连")},{"Rival.Rush",TEXT("追影")},
		{"Rival.Rise",TEXT("逆月")},{"Rival.Quick",TEXT("藏锋 · 快拔刀")},{"Rival.Delay",TEXT("藏锋 · 延迟拔刀")},
		{"Rival.Feint",TEXT("虚月")},{"Rival.ReturnL",TEXT("返月 · 左")},{"Rival.ReturnR",TEXT("返月 · 右")},
		{"Rival.Mirror",TEXT("镜返")},{"Rival.Fall",TEXT("落月")},{"Rival.Triple",TEXT("月蚀三连")},
		{"Rival.Chase",TEXT("断月")},{"Boss.SwingAndSlam",TEXT("横扫接砸地")},{"Enemy.Punch",TEXT("直拳")},
		{"Enemy.Mage.Bolt",TEXT("火焰魔弹")},
		{"Rival.EclipseBlue",TEXT("月蚀 · 镜返")},{"Rival.EclipseRed",TEXT("月蚀 · 落月")},
		{"Rival.TailBlue",TEXT("蓝光 · 藏月")},{"Rival.TailRed",TEXT("红光 · 坠月")},
		{"Rival.TempestRush",TEXT("踏月 · 追风斩")}};
	if (auto* Text = Names.Find(ID)) return *Text;
	FString Base = ID.ToString();
	const bool bPrefix = Base.RemoveFromEnd(TEXT(".Red")) || Base.RemoveFromEnd(TEXT(".Blue"));
	const bool bSlow = Base.RemoveFromEnd(TEXT("Slow"));
	const FName Opener = FName(*Base);
	if (const auto* Text = Names.Find(Opener)) return *Text;
	for (const auto& Pattern : GhostQuick::Patterns(EGhostPartner::Rival))
		if (Opener == Pattern.Move)
		{
			if (bPrefix || Pattern.Type != EGhostPatternType::Flurry) return Pattern.Label;
			return FString(Pattern.Label) + (bSlow ? TEXT(" · 慢尾") : TEXT(" · 快尾"));
		}
	return ID.ToString();
}

static FString ExchangeName(const FGhostExchange& E)
{
	// A preselected ending may still be interrupted. Reveal it only on
	// its own recorded contact, retaining the full replay ID internally.
	FString Label = Name(E.ReplayMove());
	if (!E.Opener.IsNone())
	{
		if (E.Move == TEXT("Rival.TailRed")) Label += TEXT(" · 红光坠月");
		if (E.Move == TEXT("Rival.TailBlue")) Label += TEXT(" · 蓝光藏月");
	}
	return Label;
}
}

void UGhostLabPanel::Paint(UCanvas& Canvas) const
{
	if (!Gym.IsValid() || Gym->IsHorde() || !Lab || !Recorder) return;
	if (bQuick)
	{
		PaintQuick(Canvas);
		return;
	}
	using namespace GhostLabUI;
	const float Scale = FMath::Min(Canvas.SizeX/1280.f,Canvas.SizeY/720.f);
	const FVector2D Origin((Canvas.SizeX/Scale-1280)*.5,(Canvas.SizeY/Scale-720)*.5);
	auto Pos = [&](float X,float Y){ return (Origin+FVector2D(X,Y))*Scale; };
	auto Box = [&](float X,float Y,float W,float H,C Color)
	{
		FCanvasTileItem Tile(Pos(X,Y),GWhiteTexture,FVector2D(W,H)*Scale,Color);
		Tile.BlendMode = SE_BLEND_Translucent;
		Canvas.DrawItem(Tile);
	};
	auto Text = [&](const FString& S,float X,float Y,float Size,C Color,bool Center=false)
	{
		const FSlateFontInfo Font(UEngine::GetMediumFont(),Size*Scale*.74f,Size>=16 ? TEXT("Bold") : TEXT("Regular"));
		FCanvasTextItem Label(Pos(X,Y),FText::FromString(S),Font,Color);
		Label.bCentreX = Center;
		Label.bCentreY = true;
		Canvas.DrawItem(Label);
	};
	if (!bOpen)
	{
		if (!Lab->IsActive())
		{
			if (GetWorld()->GetTimeSeconds()<6.f)
				Text(Lab->SupportsQuick() ? TEXT("P / START    快捷训练       I / 长按 VIEW    实验室")
					: TEXT("I   /   HOLD VIEW     COMBAT LAB"),640,86,13,White,true);
			const auto& Quick = Lab->QuickSettings();
			const auto* Enemy = Gym->GetEnemy();
			const auto* Action = Enemy ? Enemy->Combat.Get() : nullptr;
			const auto* Move = Action ? Action->Active : nullptr;
			if (Quick.IsRival() && Quick.bTailCue && Move && !Move->Hits.IsEmpty() && !Action->IsFrozen())
			{
				const auto& Tail = Move->Hits.Last();
				const float Lead = Move->SecondsTo(Tail.Start) - Move->SecondsTo(Action->Frame);
				const bool bRed = Tail.Threat == EGhostThreatType::Red;
				const bool bBlue = Tail.Threat == EGhostThreatType::Blue;
				if (Tail.IsDecisive() && Lead > 0.f && Lead <= .28f)
				{
					const C Tint = bRed ? Red : bBlue ? Blue : Gold;
					Box(494,532,292,34,Dark);
					Box(494,532,292*(1.f-Lead/.28f),2,Tint);
					const bool bReady = Lead < FGhostThreat::InstantSeconds * UGameplayStatics::GetGlobalTimeDilation(this);
					Text(bRed ? TEXT("红光 · 左 Shift / RB 完美闪避") :
						bBlue ? (bReady ? TEXT("蓝光 · 弹反或完美换人") : TEXT("蓝光 · 准备松防再按")) :
						bReady ? TEXT("尾刀   ·   弹反") : TEXT("尾刀   ·   松开防御"),640,550,16,Tint,true);
				}
			}
			return;
		}
		const auto& S = Lab->Settings();
		Box(379,106,522,51,Dark);
		Box(379,106,3,51,Blue);
		Text(Lab->Status(),640,121,15,White,true);
		Text(Lab->Statistics(),640,144,13,Blue,true);
		const auto Hint = Lab->Hint();
		if (!Hint.IsEmpty())
		{
			Box(382,532,516,39,Dark);
			Box(382,532,516,2,Gold);
			Text(Hint,640,553,Hint.Len()>30 ? 14 : 17,Gold,true);
		}
		auto* Combat = GetOwner()->FindComponentByClass<UGhostCombatComponent>();
		auto Frame = [&](const UGhostCombatComponent* Unit,float Y)
		{
			if (!Unit || !Unit->Active) return;
			auto& M = *Unit->Active;
			const float Rate = 275.f/FMath::Max(1.f,float(M.EndFrame-M.StartFrame));
			Box(42,Y,295,49,Dark);
			Text(FString::Printf(TEXT("%s    %.1f f"),*Name(M.ID),Unit->Frame),52,Y+15,13,White);
			Box(52,Y+31,275,6,Dim);
			for (auto& Hit:M.Hits)
				Box(52+(Hit.Start-M.StartFrame)*Rate,Y+31,FMath::Max(2.f,(Hit.End+1-Hit.Start)*Rate),6,
					Hit.IsDecisive() ? Gold : Hit.IsSwordWave() ? Blue : Red);
			Box(52+(Unit->Frame-M.StartFrame)*Rate,Y+26,2,16,White);
		};
		if (S.bFrames || Lab->IsDemo())
		{
			Frame(Combat,214);
			if (auto* Enemy=Gym->GetEnemy()) Frame(Enemy->Combat,270);
		}
		if (S.bResources && Combat)
		{
			Box(42,331,295,32,Dark);
			Text(FString::Printf(TEXT("悬停 %d     续空 %d     空闪 %d     魔手 %d"),
				FMath::Max(0,Combat->MaxHoverStrikes-Combat->AirHits),Combat->InAirDescent() ? 0 : 2-Combat->AirVolleys,int32(!Combat->bAirDodged),
				int32(Combat->Chain && !Combat->Chain->AirSpent())),52,347,14,Blue);
		}
		return;
	}
	Box(-Origin.X,-Origin.Y,Canvas.SizeX/Scale,Canvas.SizeY/Scale,C(0.f,.002f,.009f,.69f));
	Box(122,63,1036,594,Dark);
	Box(122,63,1036,2,Dim);
	Box(122,63,161,3,Blue);
	Text(TEXT("战斗实验室"),159,107,29,White);
	Text(TEXT("C O M B A T    L A B"),338,109,14,Blue);
	Text(TEXT("II    PAUSED"),1013,106,14,Dim);
	const TCHAR* Tabs[] = {TEXT("最近交锋"),TEXT("专项复练"),TEXT("自由训练"),TEXT("输入记录")};
	Box(159,180,963,1,Panel);
	for (int32 I=0; I<4; ++I)
	{
		const float X = 159.f+I*157.f;
		if (Page==I) Box(X,178,121,3,Blue);
		Text(FString::Printf(TEXT("0%d    %s"),I+1,Tabs[I]),X,157,16,Page==I?Blue:Dim);
	}
	Text(TEXT("TAB  /  LB RB     切换栏目"),912,157,13,Dim);
	const auto& Events = Recorder->Recent();
	const auto& Inputs = Recorder->Inputs();
	const auto& O = Lab->Options;
	if (Page==2)
	{
		const TCHAR* K[] = {TEXT("陪练行为"),TEXT("双方生命"),TEXT("起始距离"),TEXT("人物朝向"),TEXT("练习速度"),
			TEXT("提示强度"),TEXT("快慢分支"),TEXT("成功后反击"),TEXT("换人免冷却"),
			TEXT("魔手免冷却"),TEXT("动作有效帧"),TEXT("判定轨迹"),TEXT("空战资源"),TEXT("固定招式"),TEXT("训练界面")};
		const TCHAR* Modes[] = {TEXT("自由对决"),TEXT("木桩"),TEXT("持续架刀"),TEXT("固定出招")};
		const TCHAR* Pools[] = {TEXT("正常"),TEXT("无限"),TEXT("脱战回复")};
		const TCHAR* Dist[] = {TEXT("1.5 m"),TEXT("3 m"),TEXT("5 m"),TEXT("8 m"),TEXT("10 m")};
		const TCHAR* Angles[] = {TEXT("正面"),TEXT("侧面"),TEXT("背面")};
		const TCHAR* Hints[] = {TEXT("入门"),TEXT("熟悉"),TEXT("实战"),TEXT("盲练")};
		const TCHAR* Branches[] = {TEXT("快刀"),TEXT("慢刀"),TEXT("快慢随机"),TEXT("随机等待")};
		const TCHAR* Huds[] = {TEXT("完整"),TEXT("精简"),TEXT("隐藏")};
		auto Flag = [](bool b){ return b ? TEXT("开启") : TEXT("关闭"); };
		const auto* Hud = [&]() -> const AGhostGymHUD*
		{
			const auto* PC = GetWorld()->GetFirstPlayerController();
			return PC ? Cast<AGhostGymHUD>(PC->GetHUD()) : nullptr;
		}();
		const int32 HudMode = Hud ? int32(Hud->GetDisplayMode()) : 0;
		const FString Values[] = {Modes[O.Mode],Pools[O.Health],Dist[O.Distance],Angles[O.Angle],
			FString::Printf(TEXT("%d%%"),25*(O.Speed+1)),Hints[O.Hint],Branches[O.Variation],
			O.bFullCombo ? TEXT("连段结束") : TEXT("3 秒"),Flag(O.bParty),Flag(O.bChain),Flag(O.bFrames),
			Flag(O.bTraces),Flag(O.bResources),Lab->DrillName(O.Drill),Huds[FMath::Clamp(HudMode,0,2)]};
		static_assert(UE_ARRAY_COUNT(K) == OptionCount && UE_ARRAY_COUNT(Values) == OptionCount);
		for (int32 I=0;I<OptionCount;++I)
		{
			const float X = I>=8 ? 660.f : 159.f, Y = 225.f+(I%8)*42;
			if (I==Cursor) { Box(X,Y-18,460,36,Panel); Box(X,Y-18,3,36,Blue); }
			Text(K[I],X+16,Y,15,Dim);
			Text(Values[I],X+252,Y,16,I==Cursor ? Blue : White);
		}
		Text(TEXT("上下选择    左右修改    确认后应用"),676,559,14,Blue);
	}
	else
	{
		const int32 Rows = Page==0 ? Events.Num() : Page==1 ? Count() : FMath::Min(Inputs.Num(),10);
		const float RowHeight = FMath::Min(35.f,360.f/FMath::Max(1,Rows));
		if (!Rows) Text(TEXT("暂无记录，回到对决后再来查看"),175,237,16,Dim);
		for (int32 I=0;I<Rows;++I)
		{
			const float Y = 222.f + I*RowHeight;
			const auto* E = Page==0 ? &Events[Events.Num()-1-I] : nullptr;
			if (Cursor==I)
			{
				Box(159,Y-RowHeight*.5f+1.f,392,RowHeight-2.f,Panel);
				Box(159,Y-RowHeight*.5f+1.f,3,RowHeight-2.f,Blue);
			}
			Text(FString::Printf(TEXT("%02d"),I+1),173,Y,13,Dim);
			const auto* P = Page==3 ? &Inputs[Inputs.Num()-1-I] : nullptr;
			Text(E ? FString::Printf(TEXT("%s  ·  %d"),*ExchangeName(*E),E->CutNumber()) :
				P ? InputLabel(P->Key) : Lab->DrillName(I),215,Y,15,Cursor==I?White:Dim);
			if (E)
			{
				const TCHAR* Read = E->Result==EGhostRead::Hit ? TEXT("受击") : E->Result==EGhostRead::Break ? TEXT("破防") :
					E->Result==EGhostRead::Block ? TEXT("格挡") : E->Result==EGhostRead::Miss ? TEXT("挥空") :
					E->bReturnResolved ? (E->ReturnedStrain>0.f ? TEXT("回击") : TEXT("未中")) :
					E->Result==EGhostRead::Assist ? TEXT("完美换人") : E->Result==EGhostRead::Dodge ? TEXT("完美闪避") :
					E->Result==EGhostRead::Meet ? TEXT("弹反") : TEXT("避开");
				const bool bMissedReturn = E->bReturnResolved && E->ReturnedStrain <= 0.f;
				Text(Read,475,Y,13,bMissedReturn ? Gold : E->bSuccess ? Blue : E->Result==EGhostRead::Hit ? Red : Dim);
			}
			if (P) Text(FString::Printf(TEXT("%.3f s"),P->At),437,Y,13,Dim);
		}
		Box(581,207,541,347,Panel);
		Box(581,207,541,2,Blue);
		if (Page==0 && Rows)
		{
			const auto& E = Events[Rows-1-Cursor];
			Text(ExchangeName(E),609,247,24,White);
			Text(FString::Printf(TEXT("第 %d 段      起手 %.0f cm      朝向 %.0f°"),E.CutNumber(),E.Distance,E.Angle),609,283,14,Dim);
			Text(E.Reason,609,331,E.Reason.Len()>24 ? 15 : 19,E.bSuccess?Blue:Gold);
			const float MaxTime = FMath::Max(330.f,FMath::Max(E.LeadMs,E.LimitMs)+65.f);
			const float Pixels = 377.f/MaxTime;
			const float At = E.LeadMs<0 ? 975.f : 1010.f;
			const float Rate = E.LeadMs<0 ? FMath::Min(Pixels,105.f/-E.LeadMs) : Pixels;
			const bool Forecast = E.Result==EGhostRead::Dodge;
			Box(609,403,483,6,Dim);
			auto Span = [&](float Begin,float Length,float Y,C Color)
			{
				if (Length<=0.f) return;
				const float X = FMath::Max(609.f,At+Begin*Rate);
				const float End = FMath::Min(1092.f,At+(Begin+Length)*Rate);
				if (End>X) Box(X,Y,End-X,10,Color);
			};
			Span(-E.LimitMs,E.LimitMs,401,Blue);
			Span(E.ActiveBeginMs,E.ActiveMs,387,Red);
			Span(E.PlayerBeginMs,E.PlayerActiveMs,415,White);
			Box(At,381,2,49,White);
			if (E.bHasEdge)
			{
				const float X = At-E.LeadMs*Rate;
				Box(X-1,380,3,52,Gold);
				Text(InputLabel(E.Response),X,369,12,Gold,true);
			}
			Text(TEXT("防御窗口"),609,449,13,Blue);
			Text(TEXT("输入"),718,449,13,Gold);
			if (E.ActiveMs>0.f) Text(TEXT("敌方有效帧"),781,449,13,Red);
			if (E.PlayerActiveMs>0.f) Text(TEXT("我方有效帧"),1001,449,13,White);
			Text(Forecast ? TEXT("预计有效帧") : E.Result==EGhostRead::Miss ? TEXT("挥空") : TEXT("接触"),898,449,13,White);
			Text(FString::Printf(TEXT("窗口 %.0f ms     %s"),E.LimitMs,
				E.bHasEdge ? *FString::Printf(TEXT("输入距参考点 %+.0f ms"),E.LeadMs) : TEXT("无对应按键")),609,516,14,Dim);
		}
		else if (Page==1)
		{
			Text(Lab->DrillName(Cursor),609,247,24,White);
			const auto& Lesson = GetDefault<UGhostTrainingScenario>()->Drills[Cursor];
			Text(Lesson.Cue,609,304,16,Blue);
			Text(FString::Printf(TEXT("距离 %.0f cm    速度 %d%%"),Lesson.Gap,25*(O.Speed+1)),609,358,15,Dim);
			Text(TEXT("D / X     慢速示范后自动开始练习"),609,421,16,White);
			Text(TEXT("可在自由训练页调整速度、提示与分支"),609,495,14,Dim);
		}
		else if (Page==3 && Rows)
		{
			const auto& P = Inputs[Rows-1-Cursor];
			Text(InputLabel(P.Key),609,247,24,White);
			Text(FString::Printf(TEXT("输入帧  %llu     相对最近一键  %.0f ms"),P.Frame,(P.At-Inputs.Last().At)*1000.),609,306,15,Dim);
			Text(P.bHeld ? TEXT("已按住") : P.Cooldown>0.f ? TEXT("换人冷却中") : !P.bEligible ?
				TEXT("当前动作不可迎击") : TEXT("新输入"),609,362,17,Blue);
			Text(TEXT("只显示最近 20 秒内的输入"),609,496,14,Dim);
		}
	}
	Box(159,582,963,1,Dim);
	Text(Error.IsEmpty() ? TEXT("ENTER / A   开始      D / X   示范      R / MENU   重试      F / Y   返回自由对决      I / B   关闭") : Error,
		159,617,14,Error.IsEmpty() ? White : Red);
}
