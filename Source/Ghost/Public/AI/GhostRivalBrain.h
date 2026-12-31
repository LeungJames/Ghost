#pragma once

#include "CoreMinimal.h"

class AGhostRivalCharacter;
class UGhostRivalProfile;
struct FGhostQuickTrainingSettings;
struct FGhostResolvedHit;
struct FGhostRivalChoice;

/** A short history of visible manoeuvres. No access to pending commands or player input. */
class GHOST_API FGhostRivalBrain
{
public:
	void Observe(const AGhostRivalCharacter& Rival,const UGhostRivalProfile& Profile,double Now);
	void RegisterHit(const AGhostRivalCharacter& Rival,const FGhostResolvedHit& Hit,double Now);
	void RegisterDeflection(const AGhostRivalCharacter& Rival,double Now);
	FName Variant(const UGhostRivalProfile& Profile,const FGhostRivalChoice& Choice,bool bSecond,double Now,
		const FGhostQuickTrainingSettings* Settings = nullptr) const;
	void SpecialStarted(const UGhostRivalProfile& Profile,bool bSecond,double Now);
	bool CanAnswer(const FGhostRivalChoice& Choice,double Now) const;
	FName Choose(const AGhostRivalCharacter& Rival,const UGhostRivalProfile& Profile,const APawn& Target,double Now) const;
	void Commit(AGhostRivalCharacter& Rival,FName ID,double Now);
	void Reset();

private:
	enum class EHint : uint8 { None, Light, Rush, Charge, DodgeL, DodgeR, EarlyDodge, Ranged, Air, Circle, Count };
	struct FEvent
	{
		double At;
		EHint Hint;
	};
	struct FSight
	{
		double At = -1.;
		FVector Position = FVector::ZeroVector;
		FVector Speed = FVector::ZeroVector;
		bool bAir = false;
	};
	struct FDecision
	{
		FName Move;
		EHint Response = EHint::None;
		float Anticipation = 0.f;
	};
	struct FContact
	{
		uint32 Attack;
		int32 Window;
	};
	struct FPressure
	{
		float Score = 0.f;
		double LastHit = 0., Updated = 0.;
		TArray<FContact> Contacts;
		TArray<double> Shots;
		void Fade(const UGhostRivalProfile& Profile,double Now);
	};
	FPressure Pressure;
	FName Escape(const AGhostRivalCharacter& Rival,const UGhostRivalProfile& Profile,
		const APawn& Target,double Now) const;
	FDecision Evaluate(const AGhostRivalCharacter& Rival,const UGhostRivalProfile& Profile,
		const APawn& Target,double Now) const;
	TWeakObjectPtr<APawn> Focus;
	TArray<FEvent> History;
	TArray<FSight> Sight;
	TMap<FName,double> Used;
	double NextSample = 0., EvadeReady = 0., SpecialReady = 0.;
	double FlurryReady = 0., WaveReady = 0., EscapeReady = 0., FinaleReady = 0.;
	bool bLastLongString = false;
	bool bNextSlow = false;
	float EndingRoll = .5f;
	FVector DodgeOrigin = FVector::ZeroVector;
	FName PreviousAction, LastChoice;
	double LastExchange = -10.;
	bool bWasTrading = false;
	int32 Sequence = 0, RepeatCount = 0;
	EHint LastRead = EHint::None;
	float PreviousFrame = 0.f;
	bool bSideObserved = false;
};
