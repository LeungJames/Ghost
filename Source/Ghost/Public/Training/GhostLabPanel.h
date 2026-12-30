#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "InputCoreTypes.h"
#include "Training/GhostQuickTraining.h"
#include "GhostLabPanel.generated.h"

class UCanvas;
class UGhostTrainingComponent;
class UGhostCombatRecorder;
class AGhostGymGameMode;

namespace GhostLabUI
{
	GHOST_API FString Name(FName ID);
}

UCLASS()
class GHOST_API UGhostLabPanel final : public UActorComponent
{
	GENERATED_BODY()
public:
	UGhostLabPanel();
	bool Handle(FKey Key, EInputEvent Event, float Amount = 0.f);
	bool Open() const { return bOpen || bQuick; }
	void Paint(UCanvas& Canvas) const;
protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void TickComponent(float Delta,ELevelTick Type,FActorComponentTickFunction* Tick) override;
private:
	UPROPERTY(Transient) TObjectPtr<UGhostTrainingComponent> Lab;
	UPROPERTY(Transient) TObjectPtr<UGhostCombatRecorder> Recorder;
	TWeakObjectPtr<AGhostGymGameMode> Gym;
	bool bOpen = false, bOwnPause = false;
	double ViewDown = -1.;
	static constexpr int32 OptionCount = 15;
	int32 Page = 0, Cursor = 0;
	FString Error;
	FGhostQuickTrainingSettings Draft;
	TSet<FKey> MenuKeys;
	FVector2D Stick = FVector2D::ZeroVector;
	FIntPoint StickStep = FIntPoint::ZeroValue;
	double RepeatAt = 0.;
	bool bQuick = false;
	bool bStickHeld = false;
	bool bGamepad = false;
	void OpenQuick();
	void CloseQuick();
	void PollStick();
	void Navigate(int32 X, int32 Y);
	void QuickKey(FKey Key);
	void PaintQuick(UCanvas& Canvas) const;
	void Toggle();
	void Act(bool Demo);
	void Adjust(int32 Direction);
	int32 Count() const;
};
