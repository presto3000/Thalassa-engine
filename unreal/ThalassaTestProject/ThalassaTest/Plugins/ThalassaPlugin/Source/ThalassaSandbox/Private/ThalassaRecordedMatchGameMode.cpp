#include "ThalassaRecordedMatchGameMode.h"

#include "ThalassaSandboxScenario.h"

AThalassaRecordedMatchGameMode::AThalassaRecordedMatchGameMode()
{
	Scenarios = {UThalassaScenario_TeamFight::StaticClass()};
	StartScenarioIndex = 0;
	bRecord = true;
	ReplayName = TEXT("demo_fight");
	AutoSaveAfterSeconds = 20.0f;
}
