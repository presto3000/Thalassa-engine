#include "Rts/ThalassaRtsPlayerController.h"

#include "Components/InputComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"

#include "Core/ThalassaLog.h"
#include "Core/ThalassaOrders.h"
#include "Core/ThalassaRtsQueries.h"
#include "Core/ThalassaSimQueries.h"
#include "Local/ThalassaWorldSubsystem.h"
#include "Presentation/ThalassaCameraPawn.h"
#include "Presentation/ThalassaPresenterComponent.h"
#include "Presentation/ThalassaUnitActor.h"
#include "Rts/ThalassaBuildingGhost.h"

#define LOCTEXT_NAMESPACE "ThalassaRtsController"

AThalassaRtsPlayerController::AThalassaRtsPlayerController()
{
	RtsHudWidgetClass = nullptr;
}

const thalassa::sim::SimWorld* AThalassaRtsPlayerController::GetPresentedSim() const
{
	const UThalassaWorldSubsystem* Sim = GetSim();
	return Sim ? Sim->GetPresentedSim() : nullptr;
}

int32 AThalassaRtsPlayerController::GetViewerPlayer() const
{
	const UThalassaWorldSubsystem* Sim = GetSim();
	return Sim ? Sim->GetViewerPlayerId() : -1;
}

void AThalassaRtsPlayerController::BeginPlay()
{
	Super::BeginPlay();
	if (!IsLocalController())
	{
		return;
	}
	CreateRtsHud();
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Ghost = GetWorld()->SpawnActor<AThalassaBuildingGhost>(AThalassaBuildingGhost::StaticClass(), FTransform::Identity, Params);
	if (Ghost)
	{
		UStaticMesh* Mesh = PlacementMesh.IsNull() ? nullptr : PlacementMesh.LoadSynchronous();
		UMaterialInterface* Material = PlacementMaterial.IsNull() ? nullptr : PlacementMaterial.LoadSynchronous();
		if (!Mesh || !Material)
		{
			UE_LOG(LogThalassa, Warning, TEXT("Rts: PlacementMesh / PlacementMaterial unset or not loadable: placement shows no ghost"));
		}
		Ghost->SetLook(Mesh, Material);
	}
	ListenToSimEvents();
}

void AThalassaRtsPlayerController::CreateRtsHud()
{
	TSubclassOf<UThalassaRtsHudWidget> WidgetClass = UThalassaRtsHudWidget::StaticClass();
	if (!RtsHudWidgetClass.IsNull())
	{
		if (const TSubclassOf<UThalassaRtsHudWidget> Loaded = RtsHudWidgetClass.LoadSynchronous())
		{
			WidgetClass = Loaded;
		}
		else
		{
			UE_LOG(LogThalassa, Warning, TEXT("Rts: RtsHudWidgetClass %s not loadable; using the plain RTS HUD"), *RtsHudWidgetClass.ToString());
		}
	}
	RtsHud = CreateWidget<UThalassaRtsHudWidget>(this, WidgetClass);
	if (RtsHud)
	{
		RtsHud->AddToPlayerScreen(RtsHudZOrder);
		RtsHud->OnCardClicked.AddDynamic(this, &AThalassaRtsPlayerController::OnCardClicked);
	}
}

void AThalassaRtsPlayerController::ListenToSimEvents()
{
	if (bListeningToEvents)
	{
		return;
	}
	if (UThalassaPresenterComponent* Presenter = UThalassaPresenterComponent::FindInWorld(GetWorld()))
	{
		Presenter->OnSimEvent.AddDynamic(this, &AThalassaRtsPlayerController::OnPresentedEvent);
		bListeningToEvents = true;
	}
}

void AThalassaRtsPlayerController::SetupInputComponent()
{
	Super::SetupInputComponent();
	if (!InputComponent)
	{
		return;
	}
	BindKeyLambda(EKeys::T, [this]() { (void)PressCommandCard(4); });
	BindKeyLambda(EKeys::S, [this]() { StopSelection(); });
	const FKey Digits[kGroups] = {EKeys::One, EKeys::Two, EKeys::Three, EKeys::Four, EKeys::Five,
	                              EKeys::Six, EKeys::Seven, EKeys::Eight, EKeys::Nine, EKeys::Zero};
	for (int32 Group = 0; Group < kGroups; ++Group)
	{
		BindKeyLambda(Digits[Group], [this, Group]() { OnGroupKey(Group); });
	}
}

void AThalassaRtsPlayerController::PlayerTick(float DeltaTime)
{
	Super::PlayerTick(DeltaTime);
	if (!bListeningToEvents)
	{
		ListenToSimEvents();  // the presenter may come after the controller
	}
	UpdateGhost();
	if (RtsHud)
	{
		RtsHud->Refresh(BuildHudView());
	}
}

void AThalassaRtsPlayerController::GetHelpLines(TArray<FString>& OutLines) const
{
	OutLines.Add(TEXT("Left click / drag select | Right click: move, attack, harvest (workers on crystals), rally (buildings)"));
	OutLines.Add(TEXT("Q W E R T command card: train / build (then left click to place, Shift keeps placing)"));
	OutLines.Add(TEXT("A attack-move | S stop | Esc cancel placing / last in queue | Ctrl+digit group, digit select"));
}

bool AThalassaRtsPlayerController::IsCursorOverUi() const
{
	return Super::IsCursorOverUi() || (RtsHud && RtsHud->IsCursorOverHud());
}

// --- Selection, card -----------------------------------------------------------------------------------------------

TArray<FThalassaEntityHandle> AThalassaRtsPlayerController::GetSelectionHandles() const
{
	TArray<FThalassaEntityHandle> Handles;
	for (const AThalassaUnitActor* Unit : GetSelectedUnits())
	{
		if (Unit)
		{
			Handles.Add(Unit->EntityHandle);
		}
	}
	return Handles;
}

TArray<FThalassaRtsCardEntry> AThalassaRtsPlayerController::GetCommandCard() const
{
	return ThalassaRtsCommandCard::Make(GetPresentedSim(), GetSelectionHandles(), GetViewerPlayer());
}

bool AThalassaRtsPlayerController::PressCommandCard(int32 Slot)
{
	CancelAim();
	const TArray<FThalassaRtsCardEntry> Card = GetCommandCard();
	const FThalassaRtsCardEntry* Entry = Card.FindByPredicate([Slot](const FThalassaRtsCardEntry& E) { return E.Slot == Slot; });
	UThalassaWorldSubsystem* Sim = GetSim();
	if (!Entry || !Sim)
	{
		return false;
	}
	if (!Entry->bEnabled)
	{
		ShowRefusal(EThalassaRtsResult::UnderConstruction);
		return false;
	}
	if (Entry->Action == EThalassaRtsCardAction::Train)
	{
		const FThalassaEntityHandle Trainer = ThalassaRtsCommandCard::PickTrainer(GetPresentedSim(), GetSelectionHandles(), Entry->DefId);
		if (!Trainer.IsValid())
		{
			return false;
		}
		Sim->Train(Trainer, Entry->DefId);  // refusals come back as RtsOrderFailed (messages)
		return true;
	}
	if (!Entry->bAffordable)
	{
		ShowRefusal(EThalassaRtsResult::NotEnoughResources);
		return false;
	}
	return BeginPlacement(Entry->DefId);
}

bool AThalassaRtsPlayerController::BeginPlacement(int32 BuildingDefId)
{
	const FThalassaRtsDefInfo Info = ThalassaRtsQueries::GetDefInfo(GetPresentedSim(), BuildingDefId);
	if (!Info.bBuilding)
	{
		return false;
	}
	bool bAnyBuilder = false;
	for (const FThalassaEntityHandle& Entity : GetSelectionHandles())
	{
		const FThalassaRtsDefInfo Maker = ThalassaRtsQueries::GetDefInfo(GetPresentedSim(), ThalassaRtsQueries::GetDefId(GetPresentedSim(), Entity));
		bAnyBuilder |= Maker.bWorker && Maker.Produces.Contains(BuildingDefId);
	}
	if (!bAnyBuilder)
	{
		return false;
	}
	PlacementDefId = BuildingDefId;
	CurrentMouseCursor = EMouseCursor::Crosshairs;
	return true;
}

void AThalassaRtsPlayerController::CancelPlacement()
{
	PlacementDefId = 0;
	CurrentMouseCursor = EMouseCursor::Default;
	if (Ghost)
	{
		Ghost->HideGhost();
	}
}

bool AThalassaRtsPlayerController::PlaceBuildingAt(const FVector& Location, bool bKeepPlacing)
{
	UThalassaWorldSubsystem* Sim = GetSim();
	const FThalassaRtsDefInfo Info = ThalassaRtsQueries::GetDefInfo(GetPresentedSim(), PlacementDefId);
	if (!Sim || !Info.bBuilding)
	{
		return false;
	}
	const FVector Site = ThalassaRtsQueries::SnapBuildSite(Location, Info.FootprintHalfExtent, BuildGridCm);
	const FThalassaEntityHandle Builder = ThalassaRtsCommandCard::PickBuilder(GetPresentedSim(), GetSelectionHandles(), Info.DefId, Site);
	if (!Builder.IsValid())
	{
		CancelPlacement();
		return false;
	}
	Sim->Build(Builder, Info.DefId, Site);  // refusals (blocked, resources) come back as RtsOrderFailed
	if (!bKeepPlacing)
	{
		CancelPlacement();
	}
	return true;
}

void AThalassaRtsPlayerController::UpdateGhost()
{
	if (!Ghost)
	{
		return;
	}
	FVector Point;
	const FThalassaRtsDefInfo Info = ThalassaRtsQueries::GetDefInfo(GetPresentedSim(), PlacementDefId);
	if (PlacementDefId == 0 || !Info.bBuilding || IsCursorOverUi() || !GetGroundPointUnderCursor(Point))
	{
		Ghost->HideGhost();
		return;
	}
	const FVector Site = ThalassaRtsQueries::SnapBuildSite(Point, Info.FootprintHalfExtent, BuildGridCm);
	const bool bFits = ThalassaRtsQueries::CheckBuildSite(GetPresentedSim(), Info.DefId, Site, false) == EThalassaRtsResult::Ok;
	Ghost->ShowAt(Site, Info.FootprintHalfExtent, bFits);
}

// --- Clicks and keys -----------------------------------------------------------------------------------------------

bool AThalassaRtsPlayerController::HandleLeftPress()
{
	if (PlacementDefId == 0)
	{
		return false;
	}
	FVector Point;
	if (!IsCursorOverUi() && GetGroundPointUnderCursor(Point))
	{
		(void)PlaceBuildingAt(Point, IsShiftDown());
	}
	return true;  // a click while placing never selects
}

bool AThalassaRtsPlayerController::HandleRightClick()
{
	if (PlacementDefId != 0)
	{
		CancelPlacement();
		return true;
	}
	if (GetAimMode() != EThalassaAimMode::None)
	{
		return false;  // the base cancels the attack-move aim
	}
	FVector Ground;
	if (!GetGroundPointUnderCursor(Ground))
	{
		return true;
	}
	(void)SmartOrder(GetUnitUnderCursor(), Ground);
	return true;
}

bool AThalassaRtsPlayerController::SmartOrder(const AThalassaUnitActor* Clicked, const FVector& Ground)
{
	PruneSelection();
	UThalassaWorldSubsystem* Sim = GetSim();
	const thalassa::sim::SimWorld* World = GetPresentedSim();
	const TArray<FThalassaEntityHandle> Units = GetCommandableSelection();
	if (!Sim || Units.IsEmpty())
	{
		return false;
	}
	const int32 Viewer = GetViewerPlayer();
	const FThalassaEntityHandle Target = Clicked ? Clicked->EntityHandle : FThalassaEntityHandle();
	const bool bField = ThalassaRtsQueries::IsResourceField(World, Target);
	const bool bDropOff = ThalassaRtsQueries::IsDropOffOf(World, Target, Viewer);
	TArray<FThalassaEntityHandle> Others;
	for (const FThalassaEntityHandle& Unit : Units)
	{
		if (ThalassaRtsQueries::GetProductionStatus(World, Unit).bValid)
		{
			Sim->SetRally(Unit, bField ? Clicked->GetActorLocation() : Ground, bField ? Target : FThalassaEntityHandle());
			continue;  // a building: its rally point (a field: new workers harvest it)
		}
		const bool bWorker = ThalassaRtsQueries::IsWorker(World, Unit);
		if (bWorker && (bField || (bDropOff && ThalassaRtsQueries::CarriesLoad(World, Unit))))
		{
			Sim->Harvest(Unit, Target);
			continue;
		}
		Others.Add(Unit);
	}
	if (Others.IsEmpty())
	{
		return true;
	}
	if (Clicked && IsEnemyOfPlayer(*Clicked))
	{
		for (const FThalassaEntityHandle& Unit : Others)
		{
			SendOrder(ThalassaOrders::Attack(Unit, Target, MoveOrderSpeed));
		}
		return true;
	}
	SendGroupMove(Others, Ground, /*bAttackMove=*/false);
	return true;
}

bool AThalassaRtsPlayerController::HandleEscape()
{
	if (PlacementDefId != 0)
	{
		CancelPlacement();
		return true;
	}
	if (GetAimMode() != EThalassaAimMode::None)
	{
		return false;  // the base cancels the aim
	}
	return CancelLastProduction();
}

bool AThalassaRtsPlayerController::CancelLastProduction()
{
	UThalassaWorldSubsystem* Sim = GetSim();
	const TArray<FThalassaEntityHandle> Units = GetCommandableSelection();
	if (!Sim || Units.IsEmpty())
	{
		return false;
	}
	const FThalassaProductionStatus Production = ThalassaRtsQueries::GetProductionStatus(GetPresentedSim(), Units[0]);
	if (!Production.bValid)
	{
		return false;
	}
	if (!Production.Queue.IsEmpty())
	{
		Sim->CancelProduction(Units[0], Production.Queue.Num() - 1);
		return true;
	}
	if (Production.bUnderConstruction)
	{
		Sim->CancelProduction(Units[0], -1);
		return true;
	}
	return false;
}

void AThalassaRtsPlayerController::StopSelection()
{
	UThalassaWorldSubsystem* Sim = GetSim();
	if (!Sim)
	{
		return;
	}
	PruneSelection();
	for (const AThalassaUnitActor* Unit : GetSelectedUnits())
	{
		if (Unit && CanCommandEntity(Unit->EntityHandle) && Unit->UnitKind != EThalassaUnitKind::Building)
		{
			// A move to where it stands: every order ends there (StarCraft 2's stop).
			Sim->MoveUnitTo(Unit->EntityHandle, ThalassaSimQueries::GetTransform(GetPresentedSim(), Unit->EntityHandle).GetLocation(),
			                MoveOrderSpeed);
		}
	}
}

// --- Control groups ------------------------------------------------------------------------------------------------

void AThalassaRtsPlayerController::OnGroupKey(int32 Group)
{
	if (IsCtrlDown() || IsShiftDown())
	{
		SetControlGroup(Group, IsShiftDown() && !IsCtrlDown());
		return;
	}
	const double Now = GetWorld() ? GetWorld()->GetRealTimeSeconds() : 0.0;
	const bool bDoubleTap = LastGroupKey == Group && Now - LastGroupKeySeconds <= GroupDoubleTapSeconds;
	LastGroupKey = Group;
	LastGroupKeySeconds = Now;
	if (!SelectControlGroup(Group) || !bDoubleTap)
	{
		return;
	}
	const TArray<AThalassaUnitActor*> Selected = GetSelectedUnits();
	if (AThalassaCameraPawn* Camera = Cast<AThalassaCameraPawn>(GetPawn()); Camera && !Selected.IsEmpty() && Selected[0])
	{
		Camera->FocusOn(Selected[0]->GetActorLocation());
	}
}

void AThalassaRtsPlayerController::SetControlGroup(int32 Group, bool bAdd)
{
	if (Group < 0 || Group >= kGroups)
	{
		return;
	}
	TArray<FThalassaEntityHandle>& Members = Groups[Group];
	if (!bAdd)
	{
		Members.Reset();
	}
	for (const FThalassaEntityHandle& Unit : GetCommandableSelection())
	{
		Members.AddUnique(Unit);
	}
}

bool AThalassaRtsPlayerController::SelectControlGroup(int32 Group)
{
	if (Group < 0 || Group >= kGroups)
	{
		return false;
	}
	const UThalassaPresenterComponent* Presenter = UThalassaPresenterComponent::FindInWorld(GetWorld());
	TArray<AThalassaUnitActor*> Actors;
	TArray<FThalassaEntityHandle>& Members = Groups[Group];
	Members.RemoveAll([this](const FThalassaEntityHandle& Unit) { return !ThalassaSimQueries::IsAlive(GetPresentedSim(), Unit); });
	for (const FThalassaEntityHandle& Unit : Members)
	{
		if (AThalassaUnitActor* Actor = Presenter ? Presenter->FindActor(Unit) : nullptr)
		{
			Actors.Add(Actor);
		}
	}
	if (Actors.IsEmpty())
	{
		return false;
	}
	SetSelection(Actors);
	return true;
}

const TArray<FThalassaEntityHandle>& AThalassaRtsPlayerController::GetControlGroup(int32 Group) const
{
	static const TArray<FThalassaEntityHandle> None;
	return Group >= 0 && Group < kGroups ? Groups[Group] : None;
}

// --- HUD -----------------------------------------------------------------------------------------------------------

void AThalassaRtsPlayerController::ShowRefusal(EThalassaRtsResult Result)
{
	if (RtsHud)
	{
		RtsHud->ShowMessage(ThalassaRtsQueries::DescribeResult(Result));
	}
}

void AThalassaRtsPlayerController::OnPresentedEvent(const FThalassaSimEvent& Event)
{
	if (Event.Type != EThalassaSimEventType::RtsOrderFailed)
	{
		return;
	}
	int32 SourceOwner = -1;
	int32 SourceTeam = -1;
	if (ThalassaSimQueries::GetOwnership(GetPresentedSim(), Event.Source, SourceOwner, SourceTeam) && SourceOwner == GetViewerPlayer())
	{
		ShowRefusal(static_cast<EThalassaRtsResult>(FMath::Clamp(static_cast<int32>(Event.Value), 0,
		                                                         static_cast<int32>(EThalassaRtsResult::Unreachable))));
	}
}

FThalassaRtsHudView AThalassaRtsPlayerController::BuildHudView() const
{
	FThalassaRtsHudView View;
	const thalassa::sim::SimWorld* World = GetPresentedSim();
	View.Player = ThalassaRtsQueries::GetPlayerStatus(World, GetViewerPlayer());
	View.Card = GetCommandCard();

	int32 Winner = -1;
	int32 Loser = -1;
	if (ThalassaSimQueries::GetMatchResult(World, Winner, Loser))
	{
		View.Banner = Winner == View.Player.Team ? LOCTEXT("Victory", "VICTORY")
		            : Loser == View.Player.Team  ? LOCTEXT("Defeat", "DEFEAT")
		                                         : LOCTEXT("Ended", "MATCH OVER");
	}

	const TArray<FThalassaEntityHandle> Selection = GetSelectionHandles();
	if (Selection.IsEmpty() || !World)
	{
		return View;
	}
	const FThalassaEntityInfo First = ThalassaSimQueries::GetEntityInfo(World, Selection[0]);
	if (!First.bValid)
	{
		return View;
	}
	int32 Same = 0;
	for (const FThalassaEntityHandle& Entity : Selection)
	{
		Same += ThalassaRtsQueries::GetDefId(World, Entity) == First.DefId ? 1 : 0;
	}
	View.SelectionTitle = Same > 1 ? FText::Format(LOCTEXT("Group", "{0} x{1}"), FText::FromString(First.Name), Same)
	                               : FText::FromString(First.Name);
	if (Selection.Num() > Same)
	{
		View.SelectionLines.Add(FText::Format(LOCTEXT("Others", "and {0} other units"), Selection.Num() - Same));
	}
	if (First.bIsResourceField)
	{
		View.SelectionLines.Add(FText::Format(LOCTEXT("Left", "Crystals left: {0}"), First.ResourceAmount));
		return View;
	}
	if (First.MaxHealth > 0.0f)
	{
		View.SelectionLines.Add(FText::Format(LOCTEXT("Health", "Health {0} / {1}"), FMath::CeilToInt(First.Health),
		                                      FMath::RoundToInt(First.MaxHealth)));
	}
	if (ThalassaRtsQueries::CarriesLoad(World, Selection[0]))
	{
		View.SelectionLines.Add(LOCTEXT("Carrying", "Carrying crystals"));
	}
	const FThalassaProductionStatus Production = ThalassaRtsQueries::GetProductionStatus(World, Selection[0]);
	if (Production.bUnderConstruction)
	{
		View.bShowProgress = true;
		View.Progress = Production.ConstructionProgress;
		View.ProgressLabel = FText::Format(LOCTEXT("Building", "Under construction {0}%"),
		                                   FMath::RoundToInt(100.0f * Production.ConstructionProgress));
	}
	else if (!Production.Queue.IsEmpty())
	{
		const FString Name = ThalassaRtsQueries::GetDefInfo(World, Production.Queue[0]).Name;
		View.bShowProgress = true;
		View.Progress = Production.Progress;
		View.ProgressLabel = Production.bWaitingForSupply
			? FText::Format(LOCTEXT("Waiting", "{0}: waiting for supply"), FText::FromString(Name))
			: FText::Format(LOCTEXT("Training", "Training {0} {1}%"), FText::FromString(Name),
			                FMath::RoundToInt(100.0f * Production.Progress));
		if (Production.Queue.Num() > 1)
		{
			TArray<FString> Queued;
			for (int32 Index = 1; Index < Production.Queue.Num(); ++Index)
			{
				Queued.Add(ThalassaRtsQueries::GetDefInfo(World, Production.Queue[Index]).Name);
			}
			View.SelectionLines.Add(FText::Format(LOCTEXT("Queue", "Queued: {0}"), FText::FromString(FString::Join(Queued, TEXT(", ")))));
		}
	}
	return View;
}

#undef LOCTEXT_NAMESPACE
