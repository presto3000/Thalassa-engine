#include "Net/ThalassaNetGameMode.h"

#include "Engine/World.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

#include "Core/ThalassaLog.h"
#include "Net/ThalassaNetClientSubsystem.h"
#include "Net/ThalassaNetPlayerController.h"
#include "Presentation/ThalassaPresenterComponent.h"

AThalassaNetGameMode::AThalassaNetGameMode()
{
	PlayerControllerClass = AThalassaNetPlayerController::StaticClass();
	CameraStartLocation = FVector(0.0f, -300.0f, 0.0f);
	// The predicted world drops a dying unit about one round trip before the authoritative UnitDied event
	// arrives; keep the actor (hidden) that long so the death animation hook still reaches it.
	Presenter->GoneGraceSeconds = 3.0f;
}

void AThalassaNetGameMode::BeginPlay()
{
	Super::BeginPlay();

	UThalassaNetClientSubsystem* Net = GetWorld()->GetSubsystem<UThalassaNetClientSubsystem>();
	if (!Net)
	{
		UE_LOG(LogThalassa, Error, TEXT("ThalassaNetGameMode: no UThalassaNetClientSubsystem on this UWorld."));
		return;
	}

	const FServerTarget Target = ResolveServer();
	if (!PrepareConnection(*Net))
	{
		return;
	}
	bConnectAttempted = Net->Connect(Target.Host, Target.Port, Target.MatchId, Target.SeatToken);
}

AThalassaNetGameMode::FServerTarget AThalassaNetGameMode::ResolveServer() const
{
	FServerTarget Target;
	Target.Host = ServerAddress;
	Target.Port = ServerPort;
	Target.MatchId = MatchId;
	FString CommandLineServer;
	if (FParse::Value(FCommandLine::Get(), TEXT("ThalassaServer="), CommandLineServer))
	{
		FString PortText;
		if (CommandLineServer.Split(TEXT(":"), &Target.Host, &PortText))
		{
			Target.Port = FCString::Atoi(*PortText);
		}
		else
		{
			Target.Host = CommandLineServer;
		}
	}
	FParse::Value(FCommandLine::Get(), TEXT("ThalassaMatch="), Target.MatchId);
	return Target;
}

void AThalassaNetGameMode::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UWorld* World = GetWorld())
	{
		if (UThalassaNetClientSubsystem* Net = World->GetSubsystem<UThalassaNetClientSubsystem>())
		{
			Net->Disconnect();
		}
	}
	Super::EndPlay(EndPlayReason);
}

void AThalassaNetGameMode::GetStatusLines(TArray<FString>& OutLines) const
{
	const UThalassaNetClientSubsystem* Net = GetWorld() ? GetWorld()->GetSubsystem<UThalassaNetClientSubsystem>() : nullptr;
	OutLines.Add(TEXT("THALASSA NET CLIENT"));
	OutLines.Add(!bConnectAttempted ? FString::Printf(TEXT("not connected: %s"), Net && !Net->GetLastConnectError().IsEmpty() ? *Net->GetLastConnectError() : TEXT("see the log"))
	                                : (Net ? Net->GetStatusText() : FString(TEXT("no net subsystem"))));
}

bool AThalassaNetGameMode::PrepareConnection(UThalassaNetClientSubsystem& Net)
{
	FString MapFile;
	if (FParse::Value(FCommandLine::Get(), TEXT("ThalassaMapFile="), MapFile) && !Net.SetMapFile(MapFile))
	{
		UE_LOG(LogThalassa, Error, TEXT("ThalassaNetGameMode: cannot load the map file %s; not connecting"), *MapFile);
		return false;
	}
	return true;
}
