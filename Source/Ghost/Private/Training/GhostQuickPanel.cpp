#include "Training/GhostLabPanel.h"

#include "Characters/GhostEnemyCharacter.h"
#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Training/GhostGymGameMode.h"
#include "Training/GhostTrainingComponent.h"
#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GlobalRenderResources.h"
#include "Kismet/GameplayStatics.h"

namespace GhostQuickUI
{
	enum class ERow : uint8 { Partner, Stage, Behavior, Pattern, Poise, Attack, Defense, Pursuit, Health,
		Flurries, Waves, Escape, Tail, Finale, StringEnd, TailCue };
	struct FRow
	{
		ERow Field;
		const TCHAR* Name;
		const TCHAR* Value;
		const TCHAR* Hint;
	};
	using FRows = TArray<FRow, TInlineAllocator<12>>;
	using EMode = EGhostBehavior;
	using ELevel = EGhostIntensity;

	static bool RequiresSecond(const FGhostQuickTrainingSettings& S)
	{
		if (!S.IsRival() || S.Behavior != EMode::Fixed || S.Stage != EGhostStage::Auto) return false;
		const auto Patterns = GhostQuick::Patterns(S.Partner);
		return Patterns.IsValidIndex(S.Pattern) && Patterns[S.Pattern].bLate;
	}

	// Rendering and navigation use the same filtered row order.
	static FRows Rows(const FGhostQuickTrainingSettings& S)
	{
		static const TCHAR* Stages[] = { TEXT("自动"), TEXT("第一阶段"), TEXT("第二阶段") };
		static const TCHAR* Modes[] = { TEXT("正常对战"), TEXT("木桩"), TEXT("只防不攻"), TEXT("只攻不防"), TEXT("固定招式") };
		static const TCHAR* Levels[] = { TEXT("关闭"), TEXT("低"), TEXT("标准"), TEXT("高") };
		static const TCHAR* Escapes[] = { TEXT("关闭"), TEXT("标准"), TEXT("积极") };
		static const TCHAR* Tails[] = { TEXT("随机"), TEXT("快刀"), TEXT("延迟刀") };
		static const TCHAR* Finales[] = { TEXT("随机"), TEXT("蓝光·镜返"), TEXT("红光·落月") };
		static const TCHAR* Endings[] = { TEXT("普通"), TEXT("红光·坠月"), TEXT("蓝光·藏月"), TEXT("红蓝随机"), TEXT("三类混合") };
		FRows List;
		List.Add({ERow::Partner, TEXT("对手"), S.IsRival() ? TEXT("残月") : TEXT("陪练"),
			TEXT("更换对手将重置双方位置和生命，保留当前装备。")});
		if (S.IsRival())
			List.Add({ERow::Stage, TEXT("战斗阶段"), Stages[int32(S.Stage)], TEXT("自动模式下，残月生命降至一半时进入第二阶段。")});
		List.Add({ERow::Behavior, TEXT("AI 行为"), Modes[int32(S.Behavior)], TEXT("选择对战方式。固定招式会让对手反复使出同一招。")});
		if (S.Behavior == EMode::Dummy)
			List.Add({ERow::Poise, TEXT("真实韧性"), S.bRealPoise ? TEXT("开启") : TEXT("关闭"), TEXT("关闭后可直接挑飞木桩，练习空中连段。")});
		if (S.Behavior == EMode::Fixed)
		{
			const auto Patterns = GhostQuick::Patterns(S.Partner);
			List.Add({ERow::Pattern, TEXT("招式"), Patterns[S.Pattern].Label, S.Stage == EGhostStage::First && S.IsRival()
				? TEXT("切换至第二阶段可选择虚月、镜返等招式。") : TEXT("对手会主动调整距离并循环出招。")});
		}
		const bool bAttacks = S.Behavior != EMode::Dummy && S.Behavior != EMode::Defense;
		if (bAttacks)
			List.Add({ERow::Attack, TEXT("进攻频率"), Levels[int32(S.Attack)], TEXT("调整两轮攻击之间的等待时间，招式速度保持不变。")});
		if (S.Behavior == EMode::Duel || S.Behavior == EMode::Defense)
			List.Add({ERow::Defense, TEXT("防御频率"), Levels[int32(S.Defense)], TEXT("调整对手主动架刀或抱架的频率。")});
		if (bAttacks)
			List.Add({ERow::Pursuit, TEXT("追击强度"), Levels[int32(S.Pursuit)], TEXT("调至高档时，对手在落空后会尽可能追击。")});
		List.Add({ERow::Health, TEXT("双方无限生命"), S.bInfinite ? TEXT("开启") : TEXT("关闭"), TEXT("生命最低保留 1 点，仍会受击和破架，无法处决。")});
		if (S.IsRival() && bAttacks)
		{
			const bool bFixed = S.Behavior == EMode::Fixed;
			const auto Type = GhostQuick::Patterns(S.Partner)[S.Pattern].Type;
			if (!bFixed)
			{
				List.Add({ERow::Flurries, TEXT("高速连斩"), Levels[int32(S.Flurries)], TEXT("调整快刀连段的出招权重。中段弹反只挡下当刀。")});
				List.Add({ERow::Waves, TEXT("剑气攻势"), Levels[int32(S.Waves)], TEXT("调整剑气出招权重。弹反或完美换人均可反射。")});
				if (S.Behavior == EMode::Duel)
					List.Add({ERow::Escape, TEXT("撤步反制"), Escapes[int32(S.Escape)], TEXT("残月受压后会在能自由行动时撤步反制。")});
			}
			else if (Type == EGhostPatternType::Flurry || Type == EGhostPatternType::Mixed)
			{
				if (Type == EGhostPatternType::Flurry &&
					(S.StringEnd == EGhostStringEnd::Normal || S.StringEnd == EGhostStringEnd::Mixed))
					List.Add({ERow::Tail, TEXT("普通尾刀节奏"), Tails[int32(S.Tail)], TEXT("固定快刀或延迟刀。红蓝终式有各自的节奏。")});
				List.Add({ERow::StringEnd, TEXT("终式类型"), Endings[int32(S.StringEnd)],
					S.StringEnd == EGhostStringEnd::Mixed ? TEXT("红蓝合计一阶段 30%，二阶段 60%，其余为普通尾刀。") :
					TEXT("红光闪避，蓝光弹反或换人。红蓝随机各占一半。")});
			}
			else if (Type == EGhostPatternType::Eclipse)
				List.Add({ERow::Finale, TEXT("月蚀尾刀"), Finales[int32(S.Finale)], TEXT("蓝光可弹反或换人，红光需要完美闪避。")});
			if (bFixed ? Type != EGhostPatternType::Standard : S.Flurries != ELevel::Off || S.Waves != ELevel::Off)
				List.Add({ERow::TailCue, TEXT("尾刀提示"), S.bTailCue ? TEXT("开启") : TEXT("关闭"), TEXT("在尾刀出手前短暂显示应对提示。")});
		}
		return List;
	}

	static int32 Cycle(int32 Current, int32 Direction, int32 Count, int32 First = 0)
	{
		return First + (Current - First + Direction + Count - First) % (Count - First);
	}
}

void UGhostLabPanel::OpenQuick()
{
	const auto* HP = GetOwner()->FindComponentByClass<UGhostHealthComponent>();
	if (!HP || HP->IsDead() || Gym->AliveCount() == 0 || Gym->bExecuting ||
		UGhostExecutionComponent::Occupied(GetOwner()) || UGameplayStatics::IsGamePaused(this)) return;
	if (!UGameplayStatics::SetGamePaused(this, true)) return;
	bQuick = bOwnPause = true;
	Draft = Lab->QuickSettings();
	Cursor = 0;
	Error.Reset();
	ViewDown = -1.;
	StickStep = FIntPoint::ZeroValue;
	bStickHeld = Stick.GetAbsMax() > .25;
	SetComponentTickEnabled(true);
	if (auto* PC = GetWorld()->GetFirstPlayerController()) PC->FlushPressedKeys();
}

void UGhostLabPanel::CloseQuick()
{
	SetComponentTickEnabled(false);
	bQuick = false;
	StickStep = FIntPoint::ZeroValue;
	bStickHeld = Stick.GetAbsMax() > .25;
	if (bOwnPause) UGameplayStatics::SetGamePaused(this, false);
	bOwnPause = false;
}

void UGhostLabPanel::PollStick()
{
	// Poll the complete axis pair once per paused frame so diagonal motion
	// cannot change a setting and move the cursor in the same frame.
	const double Now = GetWorld()->GetRealTimeSeconds();
	if (!bStickHeld && Stick.GetAbsMax() >= .65)
	{
		bGamepad = bStickHeld = true;
		StickStep = FMath::Abs(Stick.Y) >= FMath::Abs(Stick.X)
			? FIntPoint(0, Stick.Y > 0. ? -1 : 1) : FIntPoint(Stick.X > 0. ? 1 : -1, 0);
		RepeatAt = Now + .35;
	}
	else
	{
		if (StickStep == FIntPoint::ZeroValue || Now < RepeatAt) return;
		RepeatAt = Now + .13;
	}
	Navigate(StickStep.X, StickStep.Y);
}

void UGhostLabPanel::Navigate(int32 X, int32 Y)
{
	using namespace GhostQuickUI;
	Error.Reset();
	const auto List = Rows(Draft);
	Cursor = Cycle(Cursor, Y, List.Num());
	if (!X) return;
	auto Intensity = [X](ELevel& Value, bool bAllowOff)
	{
		Value = ELevel(Cycle(int32(Value), X, 4, bAllowOff ? 0 : 1));
	};
	switch (List[Cursor].Field)
	{
	case ERow::Partner:
		Draft.Partner = Draft.IsRival() ? EGhostPartner::Boxer : EGhostPartner::Rival;
		Draft.Stage = EGhostStage::Auto;
		Draft.Pattern = 0;
		break;
	case ERow::Stage:
		Draft.Stage = EGhostStage(Cycle(int32(Draft.Stage), X, 3));
		if (Draft.Stage == EGhostStage::First && GhostQuick::Patterns(Draft.Partner)[Draft.Pattern].bLate)
			Draft.Pattern = 0;
		break;
	case ERow::Behavior:
		Draft.Behavior = EMode(Cycle(int32(Draft.Behavior), X, 5));
		if (Draft.Behavior == EMode::Defense && Draft.Defense == ELevel::Off) Draft.Defense = ELevel::Normal;
		break;
	case ERow::Pattern:
	{
		const auto Patterns = GhostQuick::Patterns(Draft.Partner);
		do { Draft.Pattern = Cycle(Draft.Pattern, X, Patterns.Num()); }
		while (Draft.Stage == EGhostStage::First && Patterns[Draft.Pattern].bLate);
		break;
	}
	case ERow::Poise: Draft.bRealPoise = !Draft.bRealPoise; break;
	case ERow::Attack: Intensity(Draft.Attack, false); break;
	case ERow::Defense: Intensity(Draft.Defense, Draft.Behavior == EMode::Duel); break;
	case ERow::Pursuit: Intensity(Draft.Pursuit, true); break;
	case ERow::Health: Draft.bInfinite = !Draft.bInfinite; break;
	case ERow::Flurries: Intensity(Draft.Flurries,true); break;
	case ERow::Waves: Intensity(Draft.Waves,true); break;
	case ERow::Escape: Draft.Escape = EGhostEscape(Cycle(int32(Draft.Escape), X, 3)); break;
	case ERow::Tail: Draft.Tail = EGhostTail(Cycle(int32(Draft.Tail), X, 3)); break;
	case ERow::StringEnd:
		// Keep focus when the ordinary timing option appears or disappears.
		Draft.StringEnd = EGhostStringEnd(Cycle(int32(Draft.StringEnd), X, 5));
		Cursor = Rows(Draft).IndexOfByPredicate([](const FRow& Row){ return Row.Field == ERow::StringEnd; });
		break;
	case ERow::Finale: Draft.Finale = EGhostFinale(Cycle(int32(Draft.Finale), X, 3)); break;
	case ERow::TailCue: Draft.bTailCue = !Draft.bTailCue; break;
	}
}

void UGhostLabPanel::QuickKey(FKey Key)
{
	if (Key == EKeys::Up || Key == EKeys::W || Key == EKeys::Gamepad_DPad_Up) Navigate(0,-1);
	else if (Key == EKeys::Down || Key == EKeys::S || Key == EKeys::Gamepad_DPad_Down) Navigate(0,1);
	else if (Key == EKeys::Left || Key == EKeys::A || Key == EKeys::Gamepad_DPad_Left) Navigate(-1,0);
	else if (Key == EKeys::Right || Key == EKeys::D || Key == EKeys::Gamepad_DPad_Right) Navigate(1,0);
	else if (Key == EKeys::P || Key == EKeys::BackSpace || Key == EKeys::Gamepad_FaceButton_Right || Key == EKeys::Gamepad_Special_Right)
		CloseQuick();
	else if (Key == EKeys::R || Key == EKeys::Gamepad_FaceButton_Top)
	{
		Lab->ResetQuick();
		CloseQuick();
	}
	else if (Key == EKeys::X || Key == EKeys::Gamepad_FaceButton_Left)
	{
		Draft = {};
		Cursor = 0;
		Error.Reset();
	}
	else if (Key == EKeys::Enter || Key == EKeys::Gamepad_FaceButton_Bottom)
	{
		auto Settings = Draft;
		if (GhostQuickUI::RequiresSecond(Settings)) Settings.Stage = EGhostStage::Second;
		if (Lab->ApplyQuick(Settings)) CloseQuick();
		else Error = TEXT("暂时无法应用，请稍后重试。");
	}
}

void UGhostLabPanel::PaintQuick(UCanvas& Canvas) const
{
	using namespace GhostQuickUI;
	using C = FLinearColor;
	const C Ice(.20f,.81f,1.f), White(.89f,.95f,1.f), Dim(.45f,.60f,.71f), Rose(1.f,.19f,.19f);
	const auto List = Rows(Draft);
	const float Scale = FMath::Min(Canvas.SizeX / 1280.f, Canvas.SizeY / 720.f);
	const float W = 430.f, RowHeight = FMath::Min(46.f,451.f/List.Num()), H = 191.f + RowHeight * List.Num();
	const FVector2D Origin(Canvas.SizeX - (W + 62.f)*Scale, (Canvas.SizeY - H*Scale)*.5f);
	auto Pos = [&](float X, float Y){ return Origin + FVector2D(X,Y)*Scale; };
	auto Box = [&](float X, float Y, float Width, float Height, C Color)
	{
		FCanvasTileItem Tile(Pos(X,Y), GWhiteTexture, FVector2D(Width, Height)*Scale, Color);
		Tile.BlendMode = SE_BLEND_Translucent;
		Canvas.DrawItem(Tile);
	};
	auto Text = [&](const FString& S, float X, float Y, float Size, C Color, bool bCenter = false)
	{
		const FSlateFontInfo Font(UEngine::GetMediumFont(), Size*Scale*.74f, Size >= 16.f ? TEXT("Bold") : TEXT("Regular"));
		FCanvasTextItem Label(Pos(X,Y), FText::FromString(S), Font, Color);
		Label.bCentreX = bCenter;
		Label.bCentreY = true;
		Canvas.DrawItem(Label);
	};
	auto Line = [&](float X, float Y, float X2, float Y2, C Color)
	{
		FCanvasLineItem Stroke(Pos(X,Y), Pos(X2,Y2));
		Stroke.LineThickness = 1.6f*Scale;
		Stroke.SetColor(Color);
		Canvas.DrawItem(Stroke);
	};
	Box(-Origin.X/Scale, -Origin.Y/Scale, Canvas.SizeX/Scale, Canvas.SizeY/Scale, C(0.f,.002f,.007f,.42f));
	Box(5,7,W,H,C(0,0,0,.24f));
	Box(0,0,W,H,C(.004f,.011f,.022f,.957f));
	Box(0,0,W,1,C(.23f,.36f,.44f));
	Box(0,0,87,3,Ice);
	Text(TEXT("快捷训练"),25,37,25,White);
	Text(TEXT("T R A I N I N G"),146,39,13,Ice);
	Box(337,32,3,11,Rose);
	Box(343,32,3,11,Rose);
	Text(TEXT("暂停中"),357,37,14,Dim);
	Box(23,70,W-46,1,C(.04f,.079f,.113f));

	for (int32 I=0; I<List.Num(); ++I)
	{
		const FRow& Row = List[I];
		const float Y = 98 + RowHeight*I;
		const bool bCurrent = I == Cursor;
		if (bCurrent)
		{
			const float Half = RowHeight*.5f-2.f;
			Box(12,Y-Half,W-24,2.f*Half,C(.028f,.115f,.17f));
			Box(12,Y-Half,3,2.f*Half,Ice);
			for (float Side : {-1.f,1.f})
			{
				const float X = 307 + 84 * Side;
				Line(X,Y,X-5*Side,Y+6,Ice);
				Line(X,Y,X-5*Side,Y-6,Ice);
			}
		}
		const bool bToggle = Row.Field == ERow::Health || Row.Field == ERow::Poise || Row.Field == ERow::TailCue;
		Text(Row.Name,29,Y,16,bCurrent ? White : Dim);
		Text(Row.Value,307,Y,17,bCurrent ? Ice : White,true);
		if (bToggle)
		{
			const bool bOn = Row.Field == ERow::Health ? Draft.bInfinite : Row.Field == ERow::Poise ? Draft.bRealPoise : Draft.bTailCue;
			Box(250,Y-6,24,12,bOn ? Ice : C(.12f,.19f,.23f));
			Box(bOn ? 264 : 252,Y-4,8,8,bOn ? C(.014f,.048f,.069f) : White);
		}
	}
	Box(23,H-107,W-46,1,C(.04f,.079f,.113f));
	if (!Error.IsEmpty()) Text(Error,25,H-83,14,Rose);
	else if (RequiresSecond(Draft)) Text(TEXT("此招需要第二阶段。应用时将同步切换阶段。"),25,H-83,14,C(1.f,.7f,.27f));
	else Text(List[Cursor].Hint,25,H-83,14,Dim);
	Box(0,H-57,W,57,C(.015f,.033f,.055f));
	auto Key = [&](float X, const TCHAR* Button, const TCHAR* Action, C Color)
	{
		Text(Button,X,H-29,15,Color,true);
		Text(Action,X+38,H-29,14,White,true);
	};
	Key(39,bGamepad ? TEXT("A") : TEXT("Enter"),TEXT("应用"),Ice);
	Key(137,bGamepad ? TEXT("B") : TEXT("P"),TEXT("返回"),Rose);
	Key(231,TEXT("X"),TEXT("默认"),Ice);
	Key(327,bGamepad ? TEXT("Y") : TEXT("R"),TEXT("重置"),C(1.f,.72f,.32f));
}
