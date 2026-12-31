#if WITH_DEV_AUTOMATION_TESTS

#include "Combat/Data/GhostEffects.h"
#include "Combat/GhostHealthComponent.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGhostDeathNotificationTest,"Ghost.Combat.DeathBurst.Notification",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FGhostDeathNotificationTest::RunTest(const FString&)
{
	auto* Health = NewObject<UGhostHealthComponent>();
	FGhostHitContext Contact;
	Contact.ImpactPoint = FVector(35.,15.,150.);
	int32 Deaths = 0;
	const FDelegateHandle Handle = Health->OnDied.AddLambda([&](const FGhostHitContext* Hit)
	{
		TestTrue(TEXT("Notification sees confirmed death"),Health->IsDead());
		TestTrue(TEXT("Contact is specific to this life"),Hit == (Deaths == 0 ? &Contact : nullptr));
		++Deaths;
	});
	Health->TakeHit(Health->MaxHealth-1.f,&Contact);
	TestEqual(TEXT("Nonlethal damage never disperses a fighter"),Deaths,0);
	Health->TakeHit(1.f,&Contact);
	TestEqual(TEXT("Immediate death event"),Deaths,1);
	Health->TakeHit(Health->MaxHealth);
	TestEqual(TEXT("No second burst while dead"),Deaths,1);
	Health->ResetHealth();
	Health->TakeHit(Health->MaxHealth);
	TestEqual(TEXT("A reused fighter can die again without a contact"),Deaths,2);
	Health->OnDied.Remove(Handle);
	return true;
}

#endif
