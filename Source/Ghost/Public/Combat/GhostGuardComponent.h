#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GhostGuardComponent.generated.h"

class ACharacter;
class UGhostCombatComponent;
struct FGhostHitWindow;
struct FGhostHitContext;
DECLARE_MULTICAST_DELEGATE_OneParam(FGhostBlockEvent, bool);

/** An active, directional stance. Has no effect on juggling or body mass. */
UCLASS(ClassGroup=Combat, meta=(BlueprintSpawnableComponent))
class GHOST_API UGhostGuardComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UGhostGuardComponent();
	UPROPERTY(EditDefaultsOnly, Category=Guard) FName GuardMove = TEXT("Rival.Guard");
	UPROPERTY(EditDefaultsOnly, Category=Guard) FName BreakMove = TEXT("Rival.Break");
	UPROPERTY(EditDefaultsOnly, Category=Guard) float Start = .18f;
	UPROPERTY(EditDefaultsOnly, Category=Guard) float End = 1.18f;
	UPROPERTY(EditDefaultsOnly, Category=Guard) float HalfAngle = 65.f;
	UPROPERTY(EditDefaultsOnly, Category=Guard) float BreakSeconds = 1.65f;
	UPROPERTY(EditDefaultsOnly, Category=Guard) float RecoveryDelay = 2.5f;
	UPROPERTY(EditDefaultsOnly, Category=Guard) float RecoveryPerSecond = 25.f;
	FGhostBlockEvent OnBlocked;
	FSimpleMulticastDelegate OnBroken;
	bool IsGuarding(float Fraction = 1.f) const;
	bool IsBroken() const { return bBroken; }
	bool CanExecute() const;
	float GetRatio() const { return Posture * .01f; }
	float GetPosture() const { return Posture; }
	bool Block(const FGhostHitContext& Contact,const FGhostHitWindow& Hit,float Fraction);
	bool CatchChain(ACharacter& Attacker);
	void Expose(float Seconds);
	void Reset();
protected:
	virtual void BeginPlay() override;
	virtual void TickComponent(float Delta,ELevelTick Type,FActorComponentTickFunction* Tick) override;
private:
	UPROPERTY(Transient) TObjectPtr<UGhostCombatComponent> Combat;
	float Posture = 100.f;
	double PressuredAt = -10., VulnerableUntil = -1.;
	bool bBroken = false;
	bool Faces(FVector Toward) const;
	void Absorb(float Amount, bool bLeft);
};
