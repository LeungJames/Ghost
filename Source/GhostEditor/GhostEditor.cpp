#include "Modules/ModuleManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CoreDelegates.h"

bool BuildGhostClashFX();
bool BuildGhostPresentation();
bool BuildGhostKatanaSkills();
bool BuildGhostArsenalSkills();
bool BuildGhostArsenal();
bool BuildGhostGuns();
bool BuildGhostGuards();
bool BuildGhostBoss();
bool BuildGhostBossGym();
bool BuildGhostCameraAssets();
bool BuildGhostImpactAudio();
namespace GhostEffectsAssets { bool BuildImpactMaterials(); }
namespace GhostNocturneNiagara { bool Generate(); }
bool BuildGhostEnemyAssets();
bool BuildGhostGymAssets();
bool BuildGhostCombatAssets();
bool BuildGhostBoneAssets();
bool BuildGhostEclipseAssets();
namespace GhostEffectsAssets { bool Upgrade(); }

bool BuildGhostArcaneFX();
bool BuildGhostOrbitBlades();

bool BuildGhostMage();

bool BuildGhostParty();

bool BuildGhostAssists();

bool BuildGhostHorde();

bool BuildGhostMeleePressure();

bool BuildGhostExecutions();

bool BuildGhostArcaneMix();

class FGhostEditorModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		ImpactCommand = MakeUnique<FAutoConsoleCommand>(TEXT("Ghost.BuildImpactFX"),
			TEXT("Build combat surfaces, impact layers, camera shakes and Niagara systems."), FConsoleCommandDelegate::CreateLambda([]()
			{
				const bool Materials = GhostEffectsAssets::BuildImpactMaterials();
				const bool Audio = BuildGhostImpactAudio();
				const bool Camera = BuildGhostCameraAssets();
				const bool Niagara = GhostNocturneNiagara::Generate();
				UE_LOG(LogTemp, Display, TEXT("Ghost.BuildImpactFX %s (materials=%d audio=%d camera=%d Niagara=%d)"),
					Materials && Audio && Camera && Niagara ? TEXT("PASS") : TEXT("FAIL"), Materials, Audio, Camera, Niagara);
			}));
		OrbitCommand = MakeUnique<FAutoConsoleCommand>(TEXT("Ghost.BuildOrbitBlades"),
			TEXT("Install the arcanist's orbit blades and validate their trajectories."), FConsoleCommandDelegate::CreateLambda([]()
			{
				const bool Ok = BuildGhostOrbitBlades();
				UE_LOG(LogTemp, Display, TEXT("Ghost.BuildOrbitBlades %s"), Ok ? TEXT("PASS") : TEXT("FAIL"));
			}));
		BuildArcaneFXCommand = MakeUnique<FAutoConsoleCommand>(TEXT("Ghost.BuildArcaneFX"),
			TEXT("Migrate obsolete pack notifies and create missing arcane Niagara systems."), FConsoleCommandDelegate::CreateLambda([]()
			{
				const bool Ok = BuildGhostArcaneFX();
				UE_LOG(LogTemp, Display, TEXT("Ghost.BuildArcaneFX %s"), Ok ? TEXT("PASS") : TEXT("FAIL"));
			}));
		BuildMageCommand = MakeUnique<FAutoConsoleCommand>(TEXT("Ghost.BuildMage"),
			TEXT("Install the arcane move set and root-locked spells."), FConsoleCommandDelegate::CreateLambda([]()
			{
				const bool Ok = BuildGhostMage();
				UE_LOG(LogTemp, Display, TEXT("Ghost.BuildMage %s"), Ok ? TEXT("PASS") : TEXT("FAIL"));
			}));
		BuildPartyCommand = MakeUnique<FAutoConsoleCommand>(TEXT("Ghost.BuildParty"),
			TEXT("Create the dual fighter loadout and its controls."), FConsoleCommandDelegate::CreateLambda([]()
			{
				const bool Ok = BuildGhostParty();
				UE_LOG(LogTemp, Display, TEXT("Ghost.BuildParty %s"), Ok ? TEXT("PASS") : TEXT("FAIL"));
			}));
		BuildAssistsCommand = MakeUnique<FAutoConsoleCommand>(TEXT("Ghost.BuildAssists"),
			TEXT("Install the dual-role assist attacks."), FConsoleCommandDelegate::CreateLambda([]()
			{
				const bool Ok = BuildGhostAssists();
				UE_LOG(LogTemp, Display, TEXT("Ghost.BuildAssists %s"), Ok ? TEXT("PASS") : TEXT("FAIL"));
			}));
		BuildHordeCommand = MakeUnique<FAutoConsoleCommand>(TEXT("Ghost.BuildHorde"),
			TEXT("Install the Eclipse horde encounter and its combatants."), FConsoleCommandDelegate::CreateLambda([]()
			{
				const bool Ok = BuildGhostHorde();
				UE_LOG(LogTemp, Display, TEXT("Ghost.BuildHorde %s"), Ok ? TEXT("PASS") : TEXT("FAIL"));
			}));
		BuildMeleePressureCommand = MakeUnique<FAutoConsoleCommand>(TEXT("Ghost.BuildMeleePressure"),
			TEXT("Add missing pressure attacks and poise breaks to the two ordinary melee move sets."),
			FConsoleCommandDelegate::CreateLambda([]()
			{
				const bool Ok = BuildGhostMeleePressure();
				UE_LOG(LogTemp, Display, TEXT("Ghost.BuildMeleePressure %s"), Ok ? TEXT("PASS") : TEXT("FAIL"));
			}));
		BuildExecutionsCommand = MakeUnique<FAutoConsoleCommand>(TEXT("Ghost.BuildExecutions"),
			TEXT("Install and validate the paired and ranged finishers."), FConsoleCommandDelegate::CreateLambda([]()
			{
				const bool Ok = BuildGhostExecutions();
				UE_LOG(LogTemp, Display, TEXT("Ghost.BuildExecutions %s"), Ok ? TEXT("PASS") : TEXT("FAIL"));
			}));
		BuildArcaneMixCommand = MakeUnique<FAutoConsoleCommand>(TEXT("Ghost.BuildArcaneMix"),
			TEXT("Build the seven arcane sounds and route stock cues."), FConsoleCommandDelegate::CreateLambda([]()
			{
				const bool Ok = BuildGhostArcaneMix();
				UE_LOG(LogTemp, Display, TEXT("Ghost.BuildArcaneMix %s"), Ok ? TEXT("PASS") : TEXT("FAIL"));
			}));
		PresentationCommand = MakeUnique<FAutoConsoleCommand>(TEXT("Ghost.BuildCombatPresentation"),
			TEXT("Install missing presentation assets and per-window cues without replacing tuned profiles."),
			FConsoleCommandDelegate::CreateLambda([]()
			{
				const bool Ok = BuildGhostPresentation();
				UE_LOG(LogTemp, Display, TEXT("Ghost.BuildCombatPresentation %s"), Ok ? TEXT("PASS") : TEXT("FAIL"));
			}));
		ClashCommand = MakeUnique<FAutoConsoleCommand>(TEXT("Ghost.BuildClashFX"),
			TEXT("Create missing clash feedback assets, keeping existing tuning."),
			FConsoleCommandDelegate::CreateLambda([]()
			{
				const bool Ok = BuildGhostClashFX();
				UE_LOG(LogTemp, Display, TEXT("Ghost.BuildClashFX %s"), Ok ? TEXT("PASS") : TEXT("FAIL"));
			}));
		SkillsCommand = MakeUnique<FAutoConsoleCommand>(TEXT("Ghost.BuildSkills"),
			TEXT("Install missing weapon techniques and links without replacing authored moves."),
			FConsoleCommandDelegate::CreateLambda([]()
			{
				const bool Ok = BuildGhostKatanaSkills() && BuildGhostArsenalSkills();
				UE_LOG(LogTemp, Display, TEXT("Ghost.BuildSkills %s"), Ok ? TEXT("PASS") : TEXT("FAIL"));
			}));
		ArenaCommand = MakeUnique<FAutoConsoleCommand>(TEXT("Ghost.BuildBossGym"),
			TEXT("Create the Warden duel in a separate Eclipse map."),
			FConsoleCommandDelegate::CreateLambda([]()
			{
				const bool Ok = BuildGhostGuards() && BuildGhostGuns() && BuildGhostArsenal() && BuildGhostBoss() && BuildGhostBossGym();
				UE_LOG(LogTemp, Display, TEXT("Ghost.BuildBossGym %s"), Ok ? TEXT("PASS") : TEXT("FAIL"));
			}));
		BossCommand = MakeUnique<FAutoConsoleCommand>(TEXT("Ghost.BuildBoss"),
			TEXT("Add missing Warden animation and attack assets."),
			FConsoleCommandDelegate::CreateLambda([]()
			{
				const bool Ok = BuildGhostGuards() && BuildGhostBoss();
				UE_LOG(LogTemp, Display, TEXT("Ghost.BuildBoss %s"), Ok ? TEXT("PASS") : TEXT("FAIL"));
			}));
		ArsenalCommand = MakeUnique<FAutoConsoleCommand>(TEXT("Ghost.BuildArsenal"),
			TEXT("Add missing equipment, animations and player loadout assets."),
			FConsoleCommandDelegate::CreateLambda([]()
			{
				const bool Ok = BuildGhostGuards() && BuildGhostGuns() && BuildGhostArsenal();
				UE_LOG(LogTemp, Display, TEXT("Ghost.BuildArsenal %s"), Ok ? TEXT("PASS") : TEXT("FAIL"));
			}));
		EclipseCommand = MakeUnique<FAutoConsoleCommand>(TEXT("Ghost.BuildEclipseGym"),
			TEXT("Create the Eclipse training arena from the project FBX and shader sources."),
			FConsoleCommandDelegate::CreateLambda([]()
			{
				const bool Ok = BuildGhostEclipseAssets();
				UE_LOG(LogTemp, Display, TEXT("Ghost.BuildEclipseGym %s"), Ok ? TEXT("PASS") : TEXT("FAIL"));
			}));
		BoneCommand = MakeUnique<FAutoConsoleCommand>(TEXT("Ghost.BuildBoneImpact"),
			TEXT("Create the combat post-process graph and configure impact profiles."),
			FConsoleCommandDelegate::CreateLambda([]()
			{
				const bool Ok = BuildGhostBoneAssets();
				UE_LOG(LogTemp, Display, TEXT("Ghost.BuildBoneImpact %s"), Ok ? TEXT("PASS") : TEXT("FAIL"));
			}));
		UpgradeCommand = MakeUnique<FAutoConsoleCommand>(TEXT("Ghost.UpgradeCombat"),
			TEXT("Install missing combat effects and strike assets. Run on an unloaded project."),
			FConsoleCommandDelegate::CreateLambda([]()
			{
				const bool Ok = GhostEffectsAssets::Upgrade();
				UE_LOG(LogTemp, Display, TEXT("Ghost.UpgradeCombat %s"), Ok ? TEXT("PASS") : TEXT("FAIL"));
			}));
		// Explicit opt-in only. Existing tuning and map packages are never generated on editor startup.
		GymCommand = MakeUnique<FAutoConsoleCommand>(TEXT("Ghost.BuildCombatGym"),
			TEXT("Build only the sparring floor. Use -GhostRebuildCombatGym in a commandlet to replace the generated map."),
			FConsoleCommandDelegate::CreateLambda([]()
			{
				const bool Ok = BuildGhostGymAssets();
				UE_LOG(LogTemp, Display, TEXT("Ghost.BuildCombatGym %s"), Ok ? TEXT("PASS") : TEXT("FAIL"));
			}));
		Command = MakeUnique<FAutoConsoleCommand>(TEXT("Ghost.BuildCombat"),
			TEXT("Create the combat starter assets in an unloaded project."),
			FConsoleCommandDelegate::CreateLambda([]()
			{
				const bool bSuccess = BuildGhostCameraAssets() && BuildGhostCombatAssets()
					&& BuildGhostEnemyAssets() && BuildGhostGymAssets();
				UE_LOG(LogTemp, Display, TEXT("Ghost.BuildCombat %s"), bSuccess ? TEXT("PASS") : TEXT("FAIL"));
			}));
	}

private:
	TUniquePtr<FAutoConsoleCommand> GymCommand;
	TUniquePtr<FAutoConsoleCommand> ImpactCommand;
	TUniquePtr<FAutoConsoleCommand> BuildArcaneMixCommand;
	TUniquePtr<FAutoConsoleCommand> BuildExecutionsCommand;
	TUniquePtr<FAutoConsoleCommand> BuildHordeCommand;
	TUniquePtr<FAutoConsoleCommand> BuildMeleePressureCommand;
	TUniquePtr<FAutoConsoleCommand> BuildAssistsCommand;
	TUniquePtr<FAutoConsoleCommand> BuildPartyCommand;
	TUniquePtr<FAutoConsoleCommand> BuildMageCommand;
	TUniquePtr<FAutoConsoleCommand> BuildArcaneFXCommand;
	TUniquePtr<FAutoConsoleCommand> OrbitCommand;
	TUniquePtr<FAutoConsoleCommand> PresentationCommand;
	TUniquePtr<FAutoConsoleCommand> ClashCommand;
	TUniquePtr<FAutoConsoleCommand> SkillsCommand;
	TUniquePtr<FAutoConsoleCommand> ArenaCommand;
	TUniquePtr<FAutoConsoleCommand> BossCommand;
	TUniquePtr<FAutoConsoleCommand> ArsenalCommand;
	TUniquePtr<FAutoConsoleCommand> EclipseCommand;
	TUniquePtr<FAutoConsoleCommand> BoneCommand;
	TUniquePtr<FAutoConsoleCommand> UpgradeCommand;
	TUniquePtr<FAutoConsoleCommand> Command;
};
IMPLEMENT_MODULE(FGhostEditorModule, GhostEditor)
