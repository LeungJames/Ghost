#pragma once
#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "GhostCombatRecorder.generated.h"

class AGhostEnemyCharacter;
class UGhostCombatComponent;
struct FGhostGuardResult;

enum class EGhostRead : uint8 { Hit, Meet, Dodge, Assist, Miss, Evade, Block, Break };
struct GHOST_API FGhostExchange
{
	FName Move;
	int32 Window = INDEX_NONE;
	float Distance = 0.f, Angle = 0.f;
	float PostureSpent = 0.f;
	float ErrorMs = 0.f;
	bool bTimed = false, bSuccess = false;
	FString Reason;
	double At = 0.;
	bool bMage = false;
	int32 WeaponIndex = 0;
	int32 ReserveIndex = 0;
	TSubclassOf<AGhostEnemyCharacter> EnemyClass;
	EGhostRead Result = EGhostRead::Miss;
	float LeadMs = 0.f, LimitMs = 0.f, Facing = 0.f;
	float ActiveMs = 0.f, StartMs = 0.f;
	// Time relative to contact. A missing montage sample is deliberately left blank.
	float ActiveBeginMs = 0.f, PlayerBeginMs = 0.f, PlayerActiveMs = 0.f;
	bool bHasEdge = false;
	bool bAcceptLatePress = false, bProjectile = false;
	uint32 Serial = 0;
	bool bWave = false, bReturnResolved = false;
	float ReturnedStrain = 0.f;
	FName Response;
	/** Replay the complete authored string, but diagnose the original move/window. */
	FName Opener;
	int32 LeadInWindows = 0;
	FName ReplayMove() const { return Opener.IsNone() ? Move : Opener; }
	int32 CutNumber() const { return LeadInWindows + Window + 1; }
};
struct FGhostPracticeInput
{
	FName Key;
	double At = 0.;
	uint64 Frame = 0;
	bool bEligible = false, bHeld = false;
	float Cooldown = 0.f;
	bool bWaiting = false;
};
DECLARE_MULTICAST_DELEGATE_OneParam(FGhostExchangeEvent,const FGhostExchange&);

UCLASS()
class GHOST_API UGhostCombatRecorder final : public UActorComponent
{
	GENERATED_BODY()
public:
	UGhostCombatRecorder();
	const TArray<FGhostExchange>& Recent() const { return Exchanges; }
	const TArray<FGhostPracticeInput>& Inputs() const { return Edges; }
	FGhostExchangeEvent OnExchange;
	FGhostExchangeEvent OnWaveReturn;
	void Edge(FName Key, bool bEligible=true, bool bHeld=false, float Cooldown=0.f, bool bWaiting=false);
	void ResetInputs();
	static void BeginAttack(UGhostCombatComponent& Enemy);
	static void EndAttack(UGhostCombatComponent& Enemy);
	static void Contact(UGhostCombatComponent& Enemy,uint32 Serial,int32 Window,float Fraction,
		bool bApplied,const FGhostGuardResult& Guard,FVector Velocity=FVector::ZeroVector);
	static void Resolve(UGhostCombatComponent& Enemy,uint32 Serial,int32 Window,float Fraction,
		EGhostRead Outcome,float ForecastSeconds=0.f,float DodgeLimit=0.f,float PostureSpent=0.f,
		FVector Velocity=FVector::ZeroVector);
	static void WaveReturned(UGhostCombatComponent& Enemy,uint32 Serial,int32 Window,float Strain);
protected:
	virtual void TickComponent(float Delta,ELevelTick Type,FActorComponentTickFunction* Tick) override;
private:
	struct FAttack
	{
		TWeakObjectPtr<UGhostCombatComponent> Enemy;
		uint32 Serial;
		double Start;
		FGhostExchange Setup;
		TSet<int32> Spent;
		TMap<int32,FGhostExchange> PendingEvades;
		TWeakObjectPtr<UGhostMoveSetDataAsset> Set;
	};
	TArray<FAttack> Attacks;
	TArray<FGhostPracticeInput> Edges;
	TArray<FGhostExchange> Exchanges;
	double ResetAt = -1.;
	static UGhostCombatRecorder* Find(UGhostCombatComponent& Enemy);
	void Publish(const FGhostExchange& Exchange);
	void FinishEvades(FAttack& Attack, bool bForce);
	void Record(FAttack& Attack,int32 Window,float Fraction,EGhostRead Outcome,float ForecastSeconds,float DodgeLimit,float PostureSpent,
		FVector Velocity=FVector::ZeroVector);
};
