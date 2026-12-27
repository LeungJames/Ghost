#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "InputCoreTypes.h"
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
	bool Handle(FKey Key,EInputEvent Event);
	bool Open() const { return bOpen; }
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
	int32 Page = 0, Cursor = 0;
	FString Error;
	void Toggle();
	void Act(bool Demo);
	void Adjust(int32 Direction);
	int32 Count() const;
};
