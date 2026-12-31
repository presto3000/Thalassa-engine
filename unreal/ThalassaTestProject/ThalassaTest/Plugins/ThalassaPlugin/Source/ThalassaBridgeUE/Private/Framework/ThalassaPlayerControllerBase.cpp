#include "Framework/ThalassaPlayerControllerBase.h"

#include "Blueprint/SlateBlueprintLibrary.h"
#include "Components/InputComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "InputCoreTypes.h"
#include "NiagaraSystem.h"

#include "Core/ThalassaOrders.h"
#include "Core/ThalassaSimQueries.h"
#include "Core/ThalassaSimSource.h"
#include "Core/ThalassaTerrain.h"
#include "Core/ThalassaLog.h"
#include "Framework/ThalassaSelection.h"
#include "Presentation/ThalassaAnnouncerWidget.h"
#include "Presentation/ThalassaCameraPawn.h"
#include "Presentation/ThalassaHudView.h"
#include "Presentation/ThalassaHudWidget.h"
#include "Presentation/ThalassaShopView.h"
#include "Presentation/ThalassaKillFeedWidget.h"
#include "Presentation/ThalassaMinimap.h"
#include "Presentation/ThalassaMinimapWidget.h"
#include "Presentation/ThalassaPresenterComponent.h"
#include "Presentation/ThalassaSelectionBoxWidget.h"
#include "Presentation/ThalassaUnitActor.h"
#include "Presentation/ThalassaUnitOutline.h"

AThalassaPlayerControllerBase::AThalassaPlayerControllerBase()
{
	bShowMouseCursor = true;
	bEnableClickEvents = true;
	bEnableMouseOverEvents = true;
	SelectionBoxWidgetClass = UThalassaSelectionBoxWidget::StaticClass();
	AttackMoveKeys = {EKeys::A, EKeys::SpaceBar};
	SelectAllKey = EKeys::F2;
	SelectCourierKey = EKeys::F3;
	CourierDeliverKey = EKeys::F4;
	ShopKey = EKeys::B;
	SpellbookKey = EKeys::K;
}

void AThalassaPlayerControllerBase::BeginPlay()
{
	Super::BeginPlay();
	FInputModeGameAndUI InputMode;
	InputMode.SetHideCursorDuringCapture(false);
	InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::LockAlways);  // edge panning needs the cursor inside
	SetInputMode(InputMode);
	if (IsLocalController())
	{
		CreateMinimapWidget();
		CreateSelectionBoxWidget();
		if (WantsMobaHud())
		{
			CreateHudWidget();
			CreateAnnouncerWidget();
			CreateKillFeedWidget();
		}
		CreateUnitOutline();
		// Now rather than on the first ping / order.
		(void)ResolveEffect(PingEffect);
		(void)ResolveEffect(MoveOrderEffect);
		(void)ResolveEffect(AttackOrderEffect);
	}
}

void AThalassaPlayerControllerBase::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UnitOutline)
	{
		UnitOutline->HideOutline();  // the hovered unit may stay (e.g. the controller is replaced)
		if (EndPlayReason == EEndPlayReason::Destroyed)
		{
			UnitOutline->Destroy();  // otherwise the world is going away and takes it along
		}
		UnitOutline = nullptr;
	}
	Super::EndPlay(EndPlayReason);
}

void AThalassaPlayerControllerBase::CreateUnitOutline()
{
	if (UnitOutlineClass.IsNull())
	{
		return;  // no hover outline configured for this project
	}
	const TSubclassOf<AThalassaUnitOutline> OutlineClass = UnitOutlineClass.LoadSynchronous();
	if (!OutlineClass)
	{
		UE_LOG(LogThalassa, Warning, TEXT("UnitOutlineClass %s could not be loaded: no hover outline"),
		       *UnitOutlineClass.ToString());
		return;
	}
	FActorSpawnParameters Spawn;
	Spawn.Owner = this;
	Spawn.ObjectFlags |= RF_Transient;  // never saved with the level
	UnitOutline = GetWorld()->SpawnActor<AThalassaUnitOutline>(OutlineClass, FTransform::Identity, Spawn);
}

void AThalassaPlayerControllerBase::UpdateHover()
{
	AThalassaUnitActor* Hovered = bLeftDragging ? nullptr : GetUnitUnderCursor();
	HoveredUnit = Hovered;  // GetUnitUnderCursor keeps it while the cursor stays on it (clicks pick the same unit)
	if (HudWidget)
	{
		HudWidget->SetHoveredGroundItem(Hovered && Hovered->IsPickup() ? Hovered->EntityHandle : FThalassaEntityHandle{});
	}
	if (!UnitOutline)
	{
		return;
	}
	const IThalassaSimSource* Source = ThalassaSimSource::FindActive(GetWorld());
	if (!Hovered || !Source || !ThalassaSimQueries::IsAlive(Source->GetPresentedSim(), Hovered->EntityHandle))
	{
		UnitOutline->HideOutline();  // nothing under the cursor, or a corpse (its entity is gone)
		return;
	}
	// Entities without an owner / team (a shop) glow neutral.
	int32 OwnerPlayer = -1;
	int32 Team = -1;
	if (Hovered->bIsGroundItem)
	{
		// An item on the ground glows by the player who dropped it (it is no unit: no Owner / Team component).
		const FThalassaEntityInfo Item = ThalassaSimQueries::GetEntityInfo(Source->GetPresentedSim(), Hovered->EntityHandle);
		OwnerPlayer = Item.OwnerPlayer;
		Team = Item.Team;
	}
	else
	{
		(void)ThalassaSimQueries::GetOwnership(Source->GetPresentedSim(), Hovered->EntityHandle, OwnerPlayer, Team);
	}
	UnitOutline->ShowOutline(*Hovered,
	                         ThalassaSimQueries::GetViewerRelation(OwnerPlayer, Team, Source->GetViewerPlayerId(),
	                                                               Source->GetViewerTeam()),
	                         Team, *this);
}

UNiagaraSystem* AThalassaPlayerControllerBase::ResolveEffect(const TSoftObjectPtr<UNiagaraSystem>& Effect)
{
	if (Effect.IsNull())
	{
		return nullptr;
	}
	const FSoftObjectPath Path = Effect.ToSoftObjectPath();
	if (const TObjectPtr<UNiagaraSystem>* Loaded = LoadedEffects.Find(Path))
	{
		return *Loaded;
	}
	UNiagaraSystem* System = Effect.LoadSynchronous();
	if (!System)
	{
		UE_LOG(LogThalassa, Warning, TEXT("Niagara system %s could not be loaded: its marker is not shown"), *Path.ToString());
	}
	LoadedEffects.Add(Path, System);  // null too: warned once
	return System;
}

void AThalassaPlayerControllerBase::CreateSelectionBoxWidget()
{
	if (!SelectionBoxWidgetClass)
	{
		return;  // box selection still works, it is just not drawn
	}
	SelectionBoxWidget = CreateWidget<UThalassaSelectionBoxWidget>(this, SelectionBoxWidgetClass);
	if (SelectionBoxWidget)
	{
		// The whole viewport (not the player's screen part): mouse and projected unit positions are viewport pixels.
		SelectionBoxWidget->AddToViewport(SelectionBoxZOrder);
	}
}

void AThalassaPlayerControllerBase::CreateMinimapWidget()
{
	if (MinimapWidgetClass.IsNull())
	{
		return;  // no minimap configured for this project
	}
	const TSubclassOf<UThalassaMinimapWidget> WidgetClass = MinimapWidgetClass.LoadSynchronous();
	if (!WidgetClass)
	{
		UE_LOG(LogThalassa, Warning, TEXT("MinimapWidgetClass %s could not be loaded: no minimap"),
		       *MinimapWidgetClass.ToString());
		return;
	}
	MinimapWidget = CreateWidget<UThalassaMinimapWidget>(this, WidgetClass);
	if (MinimapWidget)
	{
		MinimapWidget->ShowOnPlayerScreen(MinimapZOrder);
		MinimapWidget->OnPingAdded.AddDynamic(this, &AThalassaPlayerControllerBase::OnMinimapPing);
	}
}

void AThalassaPlayerControllerBase::CreateHudWidget()
{
	if (HudWidgetClass.IsNull())
	{
		return;  // no HUD configured for this project
	}
	const TSubclassOf<UThalassaHudWidget> WidgetClass = HudWidgetClass.LoadSynchronous();
	if (!WidgetClass)
	{
		UE_LOG(LogThalassa, Warning, TEXT("HudWidgetClass %s could not be loaded: no HUD"), *HudWidgetClass.ToString());
		return;
	}
	HudWidget = CreateWidget<UThalassaHudWidget>(this, WidgetClass);
	if (HudWidget)
	{
		HudWidget->AddToPlayerScreen(HudZOrder);
		HudWidget->OnAbilityClicked.AddDynamic(this, &AThalassaPlayerControllerBase::OnHudAbilityClicked);
		HudWidget->OnLearnClicked.AddDynamic(this, &AThalassaPlayerControllerBase::OnHudLearnClicked);
		HudWidget->OnItemClicked.AddDynamic(this, &AThalassaPlayerControllerBase::OnHudItemClicked);
		HudWidget->OnItemMoved.AddDynamic(this, &AThalassaPlayerControllerBase::OnHudItemMoved);
		HudWidget->OnCourierClicked.AddDynamic(this, &AThalassaPlayerControllerBase::OnHudCourierClicked);
		HudWidget->OnBuybackClicked.AddDynamic(this, &AThalassaPlayerControllerBase::OnHudBuybackClicked);
		HudWidget->OnShopItemBought.AddDynamic(this, &AThalassaPlayerControllerBase::OnHudShopItemBought);
		HudWidget->OnItemAction.AddDynamic(this, &AThalassaPlayerControllerBase::OnHudItemAction);
		HudWidget->OnItemDraggedToWorld.AddDynamic(this, &AThalassaPlayerControllerBase::OnHudItemDraggedToWorld);
		HudWidget->OnSpellChosen.AddDynamic(this, &AThalassaPlayerControllerBase::OnHudSpellChosen);
		ListenToPresentedEvents();
	}
}

void AThalassaPlayerControllerBase::CreateAnnouncerWidget()
{
	if (AnnouncerWidgetClass.IsNull())
	{
		return;  // no announcer configured for this project
	}
	const TSubclassOf<UThalassaAnnouncerWidget> WidgetClass = AnnouncerWidgetClass.LoadSynchronous();
	if (!WidgetClass)
	{
		UE_LOG(LogThalassa, Warning, TEXT("AnnouncerWidgetClass %s could not be loaded: no announcer"),
		       *AnnouncerWidgetClass.ToString());
		return;
	}
	AnnouncerWidget = CreateWidget<UThalassaAnnouncerWidget>(this, WidgetClass);
	if (AnnouncerWidget)
	{
		AnnouncerWidget->AddToPlayerScreen(AnnouncerZOrder);
		ListenToPresentedEvents();
	}
}

void AThalassaPlayerControllerBase::CreateKillFeedWidget()
{
	if (KillFeedWidgetClass.IsNull())
	{
		return;  // no kill feed configured for this project
	}
	const TSubclassOf<UThalassaKillFeedWidget> WidgetClass = KillFeedWidgetClass.LoadSynchronous();
	if (!WidgetClass)
	{
		UE_LOG(LogThalassa, Warning, TEXT("KillFeedWidgetClass %s could not be loaded: no kill feed"),
		       *KillFeedWidgetClass.ToString());
		return;
	}
	KillFeedWidget = CreateWidget<UThalassaKillFeedWidget>(this, WidgetClass);
	if (KillFeedWidget)
	{
		KillFeedWidget->AddToPlayerScreen(KillFeedZOrder);
		ListenToPresentedEvents();
	}
}

void AThalassaPlayerControllerBase::ListenToPresentedEvents()
{
	if (UThalassaPresenterComponent* Presenter = UThalassaPresenterComponent::FindInWorld(GetWorld()))
	{
		Presenter->OnSimEvent.AddUniqueDynamic(this, &AThalassaPlayerControllerBase::OnPresentedSimEvent);
	}
}

void AThalassaPlayerControllerBase::OnPresentedSimEvent(const FThalassaSimEvent& Event)
{
	const IThalassaSimSource* Source = ThalassaSimSource::FindActive(GetWorld());
	if (HudWidget && Source && ThalassaHud::IsGoldPopupFor(Event, Source->GetViewerPlayerId()))
	{
		HudWidget->ShowGoldPopup(Event.Location, FMath::RoundToInt(Event.Value));
	}
	if (HudWidget && Source && Event.Type == EThalassaSimEventType::AttackMissed)
	{
		const thalassa::sim::SimWorld* Sim = Source->GetPresentedSim();
		const int32 SourceOwner = ThalassaSimQueries::GetEntityInfo(Sim, Event.Source).OwnerPlayer;
		const int32 TargetOwner = ThalassaSimQueries::GetEntityInfo(Sim, Event.Target).OwnerPlayer;
		if (ThalassaHud::IsMissPopupFor(Event, SourceOwner, TargetOwner, Source->GetViewerPlayerId()))
		{
			HudWidget->ShowMissPopup(Event.Location);
		}
	}
	if (AnnouncerWidget)
	{
		AnnouncerWidget->HandleSimEvent(Event, Source);
	}
	if (KillFeedWidget)
	{
		KillFeedWidget->HandleSimEvent(Event, Source);
	}
}

void AThalassaPlayerControllerBase::Ping(FVector WorldLocation)
{
	if (MinimapWidget)
	{
		MinimapWidget->AddPing(WorldLocation);  // its OnPingAdded spawns the marker
		return;
	}
	SpawnPingEffect(WorldLocation);
}

void AThalassaPlayerControllerBase::OnMinimapPing(FVector WorldLocation)
{
	SpawnPingEffect(WorldLocation);
}

void AThalassaPlayerControllerBase::SpawnPingEffect(const FVector& WorldLocation)
{
	// None configured: the minimap's ring is the whole ping.
	(void)PingMarkers.Play(this, ResolveEffect(PingEffect),
	                       ThalassaTerrain::Lift(GetWorld(), WorldLocation) + FVector(0.0, 0.0, static_cast<double>(PingEffectHeight)),
	                       MaxPingEffects);
}

void AThalassaPlayerControllerBase::PlayOrderEffect(const TSoftObjectPtr<UNiagaraSystem>& Effect, const FVector& Destination)
{
	(void)OrderMarkers.Play(this, ResolveEffect(Effect),
	                        ThalassaTerrain::Lift(GetWorld(), Destination) + FVector(0.0, 0.0, static_cast<double>(OrderEffectHeight)),
	                        MaxOrderEffects);
}

void AThalassaPlayerControllerBase::SetupInputComponent()
{
	Super::SetupInputComponent();
	if (!InputComponent)
	{
		return;
	}
	InputComponent->BindKey(EKeys::LeftMouseButton, IE_Pressed, this, &AThalassaPlayerControllerBase::OnLeftPressed);
	InputComponent->BindKey(EKeys::LeftMouseButton, IE_Released, this, &AThalassaPlayerControllerBase::OnLeftReleased);
	InputComponent->BindKey(EKeys::RightMouseButton, IE_Pressed, this, &AThalassaPlayerControllerBase::OnRightClick);
	if (SelectAllKey.IsValid())
	{
		InputComponent->BindKey(SelectAllKey, IE_Pressed, this, &AThalassaPlayerControllerBase::SelectAll);
	}
	if (SelectCourierKey.IsValid())
	{
		InputComponent->BindKey(SelectCourierKey, IE_Pressed, this, &AThalassaPlayerControllerBase::OnSelectCourierKey);
	}
	if (CourierDeliverKey.IsValid())
	{
		InputComponent->BindKey(CourierDeliverKey, IE_Pressed, this, &AThalassaPlayerControllerBase::OnCourierDeliverKey);
	}
	for (const FKey& Key : AttackMoveKeys)
	{
		if (Key.IsValid())
		{
			InputComponent->BindKey(Key, IE_Pressed, this, &AThalassaPlayerControllerBase::BeginAttackMove);
		}
	}
	if (ShopKey.IsValid())
	{
		InputComponent->BindKey(ShopKey, IE_Pressed, this, &AThalassaPlayerControllerBase::OnShopKey);
	}
	if (SpellbookKey.IsValid())
	{
		InputComponent->BindKey(SpellbookKey, IE_Pressed, this, &AThalassaPlayerControllerBase::OnSpellbookKey);
	}
	InputComponent->BindKey(EKeys::Escape, IE_Pressed, this, &AThalassaPlayerControllerBase::OnEscapeKey);
	InputComponent->BindKey(EKeys::H, IE_Pressed, this, &AThalassaPlayerControllerBase::OnToggleHelp);
	const FKey AbilityKeys[] = {EKeys::Q, EKeys::W, EKeys::E, EKeys::R};
	for (int32 Slot = 0; Slot < 4; ++Slot)
	{
		BindKeyLambda(AbilityKeys[Slot], [this, Slot]() { OnCommandKey(Slot); });
	}
}

void AThalassaPlayerControllerBase::BindKeyLambda(const FKey& Key, TFunction<void()> Handler)
{
	if (!InputComponent)
	{
		return;
	}
	FInputKeyBinding Binding(FInputChord(Key), IE_Pressed);
	Binding.KeyDelegate.GetDelegateForManualSet().BindLambda(MoveTemp(Handler));
	InputComponent->KeyBindings.Add(MoveTemp(Binding));
}

bool AThalassaPlayerControllerBase::IsCtrlDown() const
{
	return IsInputKeyDown(EKeys::LeftControl) || IsInputKeyDown(EKeys::RightControl);
}

bool AThalassaPlayerControllerBase::IsShiftDown() const
{
	return IsInputKeyDown(EKeys::LeftShift) || IsInputKeyDown(EKeys::RightShift);
}

bool AThalassaPlayerControllerBase::IsAltDown() const
{
	return IsInputKeyDown(EKeys::LeftAlt) || IsInputKeyDown(EKeys::RightAlt);
}

void AThalassaPlayerControllerBase::GetHelpLines(TArray<FString>& OutLines) const
{
	TArray<FString> AttackMoveKeyNames;
	for (const FKey& Key : AttackMoveKeys)
	{
		AttackMoveKeyNames.Add(Key.GetDisplayName().ToString());
	}
	OutLines.Add(FString::Printf(TEXT("LMB select | LMB drag box select | Shift add / remove | %s select all | RMB move / attack enemy"),
	                             *SelectAllKey.GetDisplayName().ToString()));
	OutLines.Add(FString::Printf(TEXT("%s attack-move: LMB ground (fight on the way) / LMB unit (attack) | RMB / Esc cancel%s"),
	                             *FString::Join(AttackMoveKeyNames, TEXT(" / ")), bQuickAttackMove ? TEXT(" (quick)") : TEXT("")));
	OutLines.Add(TEXT("Q W E R cast slot 1-4 at cursor | Ctrl+Q W E R learn slot"));
	OutLines.Add(FString::Printf(TEXT("Courier: %s select | %s deliver the stash | Shift+%s home"),
	                             *SelectCourierKey.GetDisplayName().ToString(), *CourierDeliverKey.GetDisplayName().ToString(),
	                             *CourierDeliverKey.GetDisplayName().ToString()));
	OutLines.Add(TEXT("HUD: click ability / item = cast (aim with LMB, RMB / Esc cancel) | + learn | drag item = move (backpack)"));
	OutLines.Add(FString::Printf(TEXT("Shop: %s or click the gold | RMB shop item = buy | Esc close"), *ShopKey.GetDisplayName().ToString()));
	OutLines.Add(FString::Printf(TEXT("Spellbook hero: %s book | hover a spell + Q W E R (or drag it onto a slot) = put it there"),
	                             *SpellbookKey.GetDisplayName().ToString()));
	OutLines.Add(TEXT("Items: RMB = sell / drop / give to courier | drag out onto the ground = drop, onto your courier = give | RMB item on the ground = pick up"));
	OutLines.Add(TEXT("Arrows / screen edge pan | wheel zoom | Home reset camera | H hide help"));
	OutLines.Add(TEXT("Minimap: LMB / drag move camera | RMB move | Q W E R cast at point | Alt+LMB ping (also on the ground)"));
	OutLines.Add(TEXT("F9 nav debug | Ctrl+1..0 nav debug layers"));
}

TArray<AThalassaUnitActor*> AThalassaPlayerControllerBase::GetSelectedUnits() const
{
	TArray<AThalassaUnitActor*> Result;
	for (const TObjectPtr<AThalassaUnitActor>& Unit : SelectedUnits)
	{
		if (IsValid(Unit) && !Unit->IsHidden())
		{
			Result.Add(Unit.Get());
		}
	}
	return Result;
}

void AThalassaPlayerControllerBase::PlayerTick(float DeltaTime)
{
	Super::PlayerTick(DeltaTime);
	if (AThalassaCameraPawn* Camera = Cast<AThalassaCameraPawn>(GetPawn()))
	{
		Camera->SetEdgePanSuppressed(IsCursorOverUi());
	}
	RefreshPanelUnit();
	if (bLeftPressed)
	{
		if (IsInputKeyDown(EKeys::LeftMouseButton))
		{
			UpdateLeftDrag();
		}
		else
		{
			EndLeftDrag();  // the release went elsewhere (focus lost, a widget took it): drop the press, select nothing
		}
	}
	UpdateHover();
}

bool AThalassaPlayerControllerBase::IsCursorOverMinimap() const
{
	return MinimapWidget && MinimapWidget->IsCursorOverMinimap();
}

bool AThalassaPlayerControllerBase::IsCursorOverUi() const
{
	return IsCursorOverMinimap() || (HudWidget && HudWidget->IsCursorOverHud());
}

AThalassaUnitActor* AThalassaPlayerControllerBase::GetUnitUnderCursor() const
{
	if (IsCursorOverUi())
	{
		return nullptr;  // the minimap / HUD covers the world there
	}
	// The mesh the cursor trace hits (exact, the front-most), the units' pick capsules (tolerant: the gaps around a
	// thin or swaying mesh, a unit behind a tree's crown), and the unit picked last frame (kept while the cursor stays
	// on it): ThalassaSelection::PickSticky.
	FVector Origin;
	FVector Direction;
	if (!DeprojectMousePositionToWorld(Origin, Direction))
	{
		return nullptr;
	}
	FHitResult Hit;
	const AThalassaUnitActor* TraceUnit =
		GetHitResultUnderCursor(ClickTraceChannel, /*bTraceComplex=*/false, Hit) ? Cast<AThalassaUnitActor>(Hit.GetActor()) : nullptr;
	return PickUnitOnRay(Origin, Direction, TraceUnit, HoveredUnit.Get());
}

AThalassaUnitActor* AThalassaPlayerControllerBase::GetUnitAtScreenPosition(const FVector2D& ScreenPixel) const
{
	FVector Origin;
	FVector Direction;
	if (!DeprojectScreenPositionToWorld(ScreenPixel.X, ScreenPixel.Y, Origin, Direction))
	{
		return nullptr;
	}
	FHitResult Hit;
	const AThalassaUnitActor* TraceUnit = GetHitResultAtScreenPosition(ScreenPixel, ClickTraceChannel, /*bTraceComplex=*/false, Hit)
		? Cast<AThalassaUnitActor>(Hit.GetActor())
		: nullptr;
	return PickUnitOnRay(Origin, Direction, TraceUnit, nullptr);
}

AThalassaUnitActor* AThalassaPlayerControllerBase::PickUnitOnRay(const FVector& Origin, const FVector& Direction,
                                                                 const AThalassaUnitActor* TraceUnit,
                                                                 const AThalassaUnitActor* KeptUnit) const
{
	int32 TraceIndex = INDEX_NONE;
	int32 KeptIndex = INDEX_NONE;
	TArray<AThalassaUnitActor*, TInlineAllocator<64>> Actors;
	TArray<ThalassaSelection::FPickCapsule, TInlineAllocator<64>> Capsules;
	for (TActorIterator<AThalassaUnitActor> It(GetWorld()); It; ++It)
	{
		AThalassaUnitActor* Unit = *It;
		if (Unit->IsHidden() || Unit->bIsProjectile)
		{
			continue;
		}
		if (Unit == TraceUnit)
		{
			TraceIndex = Actors.Num();  // a corpse's mesh can still be clicked (inspected), as before
		}
		else if (Unit->ShowsCorpse())
		{
			continue;  // but the tolerant pick never takes a corpse
		}
		if (Unit == KeptUnit)
		{
			KeptIndex = Actors.Num();
		}
		ThalassaSelection::FPickCapsule& Capsule = Capsules.AddDefaulted_GetRef();
		Capsule.Base = Unit->GetActorLocation();
		Capsule.Radius = Unit->GetSelectionRadius() * static_cast<double>(PickRadiusScale);
		const FBox Bounds = Unit->GetOutlineBounds();
		Capsule.Height = Bounds.IsValid ? Bounds.Max.Z - Capsule.Base.Z : Capsule.Radius;
		Actors.Add(Unit);
	}
	const int32 Picked = ThalassaSelection::PickSticky(Capsules, TraceIndex, KeptIndex, Origin, Direction);
	return Picked == INDEX_NONE ? nullptr : Actors[Picked];
}

bool AThalassaPlayerControllerBase::GetGroundPointUnderCursor(FVector& OutPoint) const
{
	if (IsCursorOverMinimap())
	{
		return MinimapWidget->GetWorldPointUnderCursor(OutPoint);  // false over the minimap's frame: no point
	}
	FVector Origin, Direction;
	if (DeprojectMousePositionToWorld(Origin, Direction) && ThalassaTerrain::IntersectGround(GetWorld(), Origin, Direction, OutPoint))
	{
		return true;  // a level with high ground: the drawn ground is the terrain (it has no collision)
	}
	FHitResult Hit;
	if (GetHitResultUnderCursor(ClickTraceChannel, false, Hit) && !Cast<AThalassaUnitActor>(Hit.GetActor()))
	{
		OutPoint = Hit.Location;
		OutPoint.Z = 0.0;
		return true;
	}
	// Empty level / clicked a unit: intersect the cursor ray with the ground plane.
	return DeprojectMousePositionToWorld(Origin, Direction) && ThalassaMinimap::IntersectGroundPlane(Origin, Direction, OutPoint);
}

bool AThalassaPlayerControllerBase::GetGroundPointAtScreenPosition(const FVector2D& ScreenPixel, FVector& OutPoint) const
{
	FVector Origin, Direction;
	if (DeprojectScreenPositionToWorld(ScreenPixel.X, ScreenPixel.Y, Origin, Direction) &&
	    ThalassaTerrain::IntersectGround(GetWorld(), Origin, Direction, OutPoint))
	{
		return true;
	}
	FHitResult Hit;
	if (GetHitResultAtScreenPosition(ScreenPixel, ClickTraceChannel, false, Hit) && !Cast<AThalassaUnitActor>(Hit.GetActor()))
	{
		OutPoint = Hit.Location;
		OutPoint.Z = 0.0;
		return true;
	}
	return DeprojectScreenPositionToWorld(ScreenPixel.X, ScreenPixel.Y, Origin, Direction) &&
		ThalassaMinimap::IntersectGroundPlane(Origin, Direction, OutPoint);
}

bool AThalassaPlayerControllerBase::CanCommandEntity(const FThalassaEntityHandle& Entity) const
{
	(void)Entity;
	return false;
}

bool AThalassaPlayerControllerBase::CanCommand(const AThalassaUnitActor& Unit) const
{
	return !Unit.bIsProjectile && CanCommandEntity(Unit.EntityHandle);
}

bool AThalassaPlayerControllerBase::IsEnemyOfPlayer(const AThalassaUnitActor& Target) const
{
	const IThalassaSimSource* Source = ThalassaSimSource::FindActive(GetWorld());
	if (!Source)
	{
		return false;
	}
	int32 OwnerPlayer = -1;
	int32 Team = -1;
	return ThalassaSimQueries::GetOwnership(Source->GetPresentedSim(), Target.EntityHandle, OwnerPlayer, Team) &&
		Team != Source->GetViewerTeam();
}

void AThalassaPlayerControllerBase::SendCommand(const thalassa::sim::Command& Command)
{
	(void)Command;
}

void AThalassaPlayerControllerBase::SendOrder(const std::optional<thalassa::sim::Command>& Order)
{
	if (Order)
	{
		SendCommand(*Order);
	}
}

void AThalassaPlayerControllerBase::SendGroupMove(const TArray<FThalassaEntityHandle>& Units, const FVector& Destination,
                                                  bool bAttackMove)
{
	const IThalassaSimSource* Source = ThalassaSimSource::FindActive(GetWorld());
	const thalassa::sim::SimWorld* Sim = Source ? Source->GetPresentedSim() : nullptr;
	if (!Sim)
	{
		return;
	}
	for (const thalassa::sim::Command& Order :
	     ThalassaOrders::GroupMove(*Sim, Units, Destination, MoveOrderSpeed, /*SpacingCm=*/120.0f, bAttackMove))
	{
		SendCommand(Order);
	}
}

void AThalassaPlayerControllerBase::ClearSelection()
{
	for (const TObjectPtr<AThalassaUnitActor>& Unit : SelectedUnits)
	{
		if (IsValid(Unit))
		{
			Unit->SetSelected(false);
		}
	}
	SelectedUnits.Reset();
}

void AThalassaPlayerControllerBase::SetSelection(const TArray<AThalassaUnitActor*>& Units)
{
	for (const TObjectPtr<AThalassaUnitActor>& Unit : SelectedUnits)
	{
		if (IsValid(Unit) && !Units.Contains(Unit.Get()))
		{
			Unit->SetSelected(false);
		}
	}
	SelectedUnits.Reset();
	for (AThalassaUnitActor* Unit : Units)
	{
		if (IsValid(Unit) && !Unit->IsHidden() && !Unit->bIsProjectile && !SelectedUnits.Contains(Unit))
		{
			Unit->SetSelected(true);
			SelectedUnits.Add(Unit);
		}
	}
}

void AThalassaPlayerControllerBase::ClickSelect(AThalassaUnitActor* Unit, bool bShift)
{
	if (!IsValid(Unit) || Unit->IsHidden() || Unit->bIsProjectile)
	{
		return;
	}
	PruneSelection();
	SetSelection(ThalassaSelection::AfterUnitClick(GetSelectedUnits(), GetCommandableSelection().Num() > 0, Unit,
	                                               CanCommand(*Unit), bShift));
}

void AThalassaPlayerControllerBase::BoxSelect(const FBox2D& ScreenBox, bool bShift)
{
	PruneSelection();
	// Each unit as its ring looks on screen: the projected center plus the ring radius measured along the camera's
	// right axis (horizontal, as the camera has no roll, so not foreshortened by the camera's pitch).
	const FVector CameraRight = PlayerCameraManager
		? FRotationMatrix(PlayerCameraManager->GetCameraRotation()).GetUnitAxis(EAxis::Y)
		: FVector::RightVector;
	TArray<AThalassaUnitActor*> Actors;
	TArray<ThalassaSelection::FBoxCandidate> Candidates;
	for (TActorIterator<AThalassaUnitActor> It(GetWorld()); It; ++It)
	{
		AThalassaUnitActor* Unit = *It;
		FVector2D Center;
		if (Unit->IsHidden() || Unit->bIsProjectile || !ProjectWorldLocationToScreen(Unit->GetActorLocation(), Center))
		{
			continue;  // fogged / retired, a projectile, or behind the camera
		}
		FVector2D Edge;
		const bool bEdge =
			ProjectWorldLocationToScreen(Unit->GetActorLocation() + CameraRight * Unit->GetSelectionRadius(), Edge);
		ThalassaSelection::FBoxCandidate& Candidate = Candidates.AddDefaulted_GetRef();
		Candidate.ScreenCenter = Center;
		Candidate.ScreenRadius = bEdge ? FVector2D::Distance(Center, Edge) : 0.0;
		Candidate.bCommandable = CanCommand(*Unit);
		Candidate.bHero = Unit->UnitKind == EThalassaUnitKind::Hero;
		Candidate.EntityIndex = Unit->EntityHandle.Index;
		Actors.Add(Unit);
	}
	TArray<AThalassaUnitActor*> Picked;
	for (const int32 Index : ThalassaSelection::PickInBox(Candidates, ScreenBox))
	{
		Picked.Add(Actors[Index]);
	}
	SetSelection(ThalassaSelection::AfterBox(GetSelectedUnits(), GetCommandableSelection().Num() > 0, Picked, bShift));
}

void AThalassaPlayerControllerBase::PruneSelection()
{
	for (int32 I = SelectedUnits.Num() - 1; I >= 0; --I)
	{
		AThalassaUnitActor* Unit = SelectedUnits[I];
		if (!IsValid(Unit) || Unit->IsHidden())
		{
			if (IsValid(Unit))
			{
				Unit->SetSelected(false);  // its ring must not show up again when it comes out of the fog
			}
			SelectedUnits.RemoveAt(I);
		}
	}
}

TArray<FThalassaEntityHandle> AThalassaPlayerControllerBase::GetCommandableSelection() const
{
	TArray<FThalassaEntityHandle> Result;
	for (const TObjectPtr<AThalassaUnitActor>& Unit : SelectedUnits)
	{
		if (IsValid(Unit) && !Unit->IsHidden() && CanCommand(*Unit))
		{
			Result.Add(Unit->EntityHandle);
		}
	}
	return Result;
}

void AThalassaPlayerControllerBase::OnLeftPressed()
{
	if (HandleLeftPress())
	{
		return;
	}
	if (HudWidget)
	{
		HudWidget->CloseItemMenu();  // a click in the world closes the item menu (its own lines are buttons)
	}
	if (AimMode == EThalassaAimMode::AttackMove)
	{
		(void)AttackMoveAtCursor();  // the click aims the attack-move: no selection
		return;
	}
	if (AimMode != EThalassaAimMode::None)
	{
		(void)AimedOrderAtCursor();  // the click aims the ability / item: no selection
		return;
	}
	if (IsAltDown())
	{
		// A local ping on the ground (on the minimap the widget handles Alt+LMB itself); the selection stays.
		FVector Point;
		if (GetGroundPointUnderCursor(Point))
		{
			Ping(Point);
		}
		return;
	}
	float X = 0.0f;
	float Y = 0.0f;
	if (IsCursorOverUi() || !GetMousePosition(X, Y))
	{
		return;  // the minimap / HUD handle their own clicks; no cursor in the viewport: nothing to select
	}
	bLeftPressed = true;
	bLeftDragging = false;
	LeftPressPosition = FVector2D(X, Y);
	LeftCursorPosition = LeftPressPosition;
}

void AThalassaPlayerControllerBase::UpdateLeftDrag()
{
	float X = 0.0f;
	float Y = 0.0f;
	if (GetMousePosition(X, Y))
	{
		LeftCursorPosition = FVector2D(X, Y);
	}
	if (!bLeftDragging &&
	    ThalassaSelection::IsDrag(LeftPressPosition, LeftCursorPosition, static_cast<double>(DragSelectThresholdPixels)))
	{
		bLeftDragging = true;
	}
	if (bLeftDragging && SelectionBoxWidget)
	{
		int32 Width = 0;
		int32 Height = 0;
		GetViewportSize(Width, Height);
		SelectionBoxWidget->ShowBox(ThalassaSelection::MakeScreenBox(LeftPressPosition, LeftCursorPosition),
		                            FVector2D(Width, Height));
	}
}

void AThalassaPlayerControllerBase::EndLeftDrag()
{
	bLeftPressed = false;
	bLeftDragging = false;
	if (SelectionBoxWidget)
	{
		SelectionBoxWidget->HideBox();
	}
}

void AThalassaPlayerControllerBase::OnLeftReleased()
{
	if (!bLeftPressed)
	{
		return;  // the press was a ping or on the minimap
	}
	UpdateLeftDrag();  // a quick drag can start and end between two player ticks
	const bool bBox = bLeftDragging;
	const FBox2D Box = ThalassaSelection::MakeScreenBox(LeftPressPosition, LeftCursorPosition);
	EndLeftDrag();
	if (bBox)
	{
		BoxSelect(Box, IsShiftDown());
	}
	else if (AThalassaUnitActor* Clicked = GetUnitUnderCursor())
	{
		ClickSelect(Clicked, IsShiftDown());
	}
	// A click on the ground keeps the selection (Dota).
}

void AThalassaPlayerControllerBase::SelectAll()
{
	TArray<AThalassaUnitActor*> Actors;
	TArray<ThalassaSelection::FBoxCandidate> Candidates;
	TArray<int32> Order;
	for (TActorIterator<AThalassaUnitActor> It(GetWorld()); It; ++It)
	{
		AThalassaUnitActor* Unit = *It;
		if (!Unit->IsHidden() && !Unit->bIsProjectile && Unit->UnitKind != EThalassaUnitKind::Courier && CanCommand(*Unit))
		{
			ThalassaSelection::FBoxCandidate& Candidate = Candidates.AddDefaulted_GetRef();
			Candidate.bCommandable = true;
			Candidate.bHero = Unit->UnitKind == EThalassaUnitKind::Hero;
			Candidate.EntityIndex = Unit->EntityHandle.Index;
			Order.Add(Actors.Add(Unit));
		}
	}
	if (Actors.Num() == 0)
	{
		return;  // nothing of yours on the map: the selection stays
	}
	ThalassaSelection::SortGroupOrder(Order, Candidates);
	TArray<AThalassaUnitActor*> Group;
	for (const int32 Index : Order)
	{
		Group.Add(Actors[Index]);
	}
	SetSelection(Group);
}

AThalassaUnitActor* AThalassaPlayerControllerBase::FindViewerCourierActor() const
{
	const IThalassaSimSource* Source = ThalassaSimSource::FindActive(GetWorld());
	if (!Source)
	{
		return nullptr;
	}
	const FThalassaPlayerStatus Viewer = ThalassaSimQueries::GetPlayerStatus(Source->GetPresentedSim(), Source->GetViewerPlayerId());
	if (!Viewer.Courier.IsValid() || Viewer.bCourierDead)
	{
		return nullptr;
	}
	for (TActorIterator<AThalassaUnitActor> It(GetWorld()); It; ++It)
	{
		if (It->EntityHandle == Viewer.Courier && !It->IsHidden())
		{
			return *It;
		}
	}
	return nullptr;
}

bool AThalassaPlayerControllerBase::SelectCourier()
{
	AThalassaUnitActor* Courier = FindViewerCourierActor();
	if (!Courier)
	{
		return false;
	}
	CancelAim();
	SetSelection({Courier});
	return true;
}

bool AThalassaPlayerControllerBase::OrderCourier(EThalassaCourierOrder Order)
{
	const AThalassaUnitActor* Courier = FindViewerCourierActor();
	if (!Courier || !CanCommand(*Courier))
	{
		return false;
	}
	SendOrder(ThalassaOrders::Courier(Courier->EntityHandle, Order));
	return true;
}

bool AThalassaPlayerControllerBase::BuyBack()
{
	const IThalassaSimSource* Source = ThalassaSimSource::FindActive(GetWorld());
	const FThalassaPlayerStatus Viewer = ThalassaSimQueries::GetPlayerStatus(Source ? Source->GetPresentedSim() : nullptr,
	                                                                         Source ? Source->GetViewerPlayerId() : -1);
	if (!Viewer.bHeroDead || !CanCommandEntity(Viewer.Hero))
	{
		return false;
	}
	SendOrder(ThalassaOrders::BuyBack(Viewer.Hero));
	return true;
}

void AThalassaPlayerControllerBase::OnHudCourierClicked(EThalassaHudCourierAction Action)
{
	switch (Action)
	{
	case EThalassaHudCourierAction::Select: (void)SelectCourier(); break;
	case EThalassaHudCourierAction::Deliver: (void)OrderCourier(EThalassaCourierOrder::Deliver); break;
	case EThalassaHudCourierAction::Return: (void)OrderCourier(EThalassaCourierOrder::Return); break;
	}
}

void AThalassaPlayerControllerBase::OnRightClick()
{
	if (HandleRightClick())
	{
		return;
	}
	if (AimMode != EThalassaAimMode::None)
	{
		CancelAim();  // Dota: right click cancels the aiming
		return;
	}
	if (HudWidget)
	{
		HudWidget->CloseItemMenu();
	}
	PruneSelection();
	const TArray<FThalassaEntityHandle> Units = GetCommandableSelection();
	if (Units.Num() == 0)
	{
		return;
	}
	if (const AThalassaUnitActor* Item = GetUnitUnderCursor(); Item && Item->IsPickup())
	{
		(void)PickUpItem(Item->EntityHandle);  // Dota: a right click on an item on the ground / a rune takes it
		return;
	}
	// Order markers mark ground points only: a click on a unit (attacking an enemy, or moving onto a unit of your
	// team) shows none, the unit itself is the target (Dota).
	const AThalassaUnitActor* Clicked = GetUnitUnderCursor();
	if (Clicked && IsEnemyOfPlayer(*Clicked))
	{
		for (const FThalassaEntityHandle& Unit : Units)
		{
			SendOrder(ThalassaOrders::Attack(Unit, Clicked->EntityHandle, MoveOrderSpeed));
		}
		return;
	}
	FVector Destination;
	if (GetGroundPointUnderCursor(Destination))
	{
		SendGroupMove(Units, Destination, /*bAttackMove=*/false);
		if (!Clicked)
		{
			PlayOrderEffect(MoveOrderEffect, Destination);
		}
	}
}

void AThalassaPlayerControllerBase::BeginAttackMove()
{
	PruneSelection();
	if (GetCommandableSelection().Num() == 0)
	{
		return;  // nothing to order (also the replay viewer, where nothing is commandable)
	}
	if (bQuickAttackMove)
	{
		(void)AttackMoveAtCursor();
		return;
	}
	BeginAim(EThalassaAimMode::AttackMove, -1);
}

void AThalassaPlayerControllerBase::BeginAim(EThalassaAimMode Mode, int32 Slot)
{
	AimMode = Mode;
	AimSlot = Slot;
	AimUnit = Mode == EThalassaAimMode::Ability || Mode == EThalassaAimMode::Item ? PanelUnit : FThalassaEntityHandle{};
	CurrentMouseCursor = EMouseCursor::Crosshairs;
}

void AThalassaPlayerControllerBase::CancelAim()
{
	AimMode = EThalassaAimMode::None;
	AimSlot = -1;
	AimUnit = FThalassaEntityHandle{};
	CurrentMouseCursor = DefaultMouseCursor;
}

bool AThalassaPlayerControllerBase::AttackMoveAtCursor()
{
	CancelAim();
	PruneSelection();
	const TArray<FThalassaEntityHandle> Units = GetCommandableSelection();
	if (Units.Num() == 0)
	{
		return false;
	}
	// A unit under the cursor is attacked (an ally only if the simulation allows a deny), unless it is one of the
	// ordered units.
	if (const AThalassaUnitActor* Clicked = GetUnitUnderCursor())
	{
		if (!Units.Contains(Clicked->EntityHandle))
		{
			for (const FThalassaEntityHandle& Unit : Units)
			{
				SendOrder(ThalassaOrders::Attack(Unit, Clicked->EntityHandle, MoveOrderSpeed));
			}
			return true;  // the unit is the target: no ground marker
		}
	}
	FVector Destination;
	if (!GetGroundPointUnderCursor(Destination))
	{
		return false;
	}
	SendGroupMove(Units, Destination, /*bAttackMove=*/true);
	PlayOrderEffect(AttackOrderEffect, Destination);
	return true;
}

bool AThalassaPlayerControllerBase::GetCursorAim(FThalassaEntityHandle& OutTarget, FVector& OutPoint) const
{
	const AThalassaUnitActor* TargetActor = GetUnitUnderCursor();
	OutTarget = TargetActor ? TargetActor->EntityHandle : FThalassaEntityHandle{};
	if (GetGroundPointUnderCursor(OutPoint))
	{
		return true;
	}
	if (TargetActor)
	{
		OutPoint = TargetActor->GetActorLocation();
		return true;
	}
	OutPoint = FVector::ZeroVector;
	return false;
}

void AThalassaPlayerControllerBase::OnAbilityKey(int32 Slot)
{
	CancelAim();  // another order key ends the aiming
	RefreshPanelUnit();
	if (!bPanelUnitCommandable)
	{
		return;
	}
	if (IsCtrlDown())
	{
		SendOrder(ThalassaOrders::Learn(PanelUnit, Slot));
		return;
	}
	// Over a spell of the open book panel: Q W E R put it into that slot instead of casting.
	if (const int32 BookIndex = HudWidget ? HudWidget->GetHoveredSpellIndex() : -1; BookIndex >= 0)
	{
		(void)PutSpellInSlot(BookIndex, Slot);
		return;
	}
	// Quick cast: aimed at the cursor right away (the simulation ignores the aim of an ability without a target).
	FThalassaEntityHandle Target;
	FVector Point;
	(void)GetCursorAim(Target, Point);
	AimAtTree(PanelUnit, /*bItem=*/false, Slot, Point, Target);
	SendOrder(ThalassaOrders::Cast(PanelUnit, Slot, Target, Point));
}

void AThalassaPlayerControllerBase::AimAtTree(const FThalassaEntityHandle& Unit, bool bItem, int32 Slot,
                                              const FVector& Point, FThalassaEntityHandle& InOutTarget) const
{
	const thalassa::sim::SimWorld* Sim = ThalassaSimSource::FindActiveSim(GetWorld());
	const FThalassaEntityInfo Info = ThalassaSimQueries::GetEntityInfo(Sim, Unit);
	const EThalassaAbilityTarget Kind =
		bItem ? (Info.Items.IsValidIndex(Slot) ? Info.Items[Slot].Target : EThalassaAbilityTarget::None)
		      : (Info.Abilities.IsValidIndex(Slot) ? Info.Abilities[Slot].Target : EThalassaAbilityTarget::None);
	if (Kind == EThalassaAbilityTarget::Tree)
	{
		InOutTarget = ThalassaSimQueries::FindStandingTree(Sim, Point, TreePickRadiusCm);
	}
}

void AThalassaPlayerControllerBase::RefreshPanelUnit()
{
	PruneSelection();
	PanelUnit = FThalassaEntityHandle{};
	bPanelUnitCommandable = false;
	const TArray<AThalassaUnitActor*> Selected = GetSelectedUnits();
	if (Selected.Num() > 0)
	{
		PanelUnit = Selected[0]->EntityHandle;
		bPanelUnitCommandable = CanCommand(*Selected[0]);
	}
	else if (const IThalassaSimSource* Source = ThalassaSimSource::FindActive(GetWorld()))
	{
		// Nothing selected: the viewer's hero (an observer has none), if it is drawn (alive, not in the fog).
		const FThalassaPlayerStatus Viewer =
			ThalassaSimQueries::GetPlayerStatus(Source->GetPresentedSim(), Source->GetViewerPlayerId());
		const UThalassaPresenterComponent* Presenter = UThalassaPresenterComponent::FindInWorld(GetWorld());
		const AThalassaUnitActor* HeroActor = Viewer.bHeroAlive && Presenter ? Presenter->FindActor(Viewer.Hero) : nullptr;
		if (HeroActor && !HeroActor->IsHidden())
		{
			PanelUnit = Viewer.Hero;
			bPanelUnitCommandable = CanCommand(*HeroActor);
		}
	}
	if (HudWidget)
	{
		HudWidget->SetShownUnit(PanelUnit, bPanelUnitCommandable);
		HudWidget->SetCanTrade(GetShopper().IsValid());
	}
}

FThalassaEntityHandle AThalassaPlayerControllerBase::GetShopper() const
{
	const IThalassaSimSource* Source = ThalassaSimSource::FindActive(GetWorld());
	const thalassa::sim::SimWorld* Sim = Source ? Source->GetPresentedSim() : nullptr;
	if (!Sim)
	{
		return FThalassaEntityHandle{};
	}
	const FThalassaEntityInfo Panel = bPanelUnitCommandable ? ThalassaSimQueries::GetEntityInfo(Sim, PanelUnit) : FThalassaEntityInfo();
	if (Panel.Items.Num() > 0 && !Panel.bItemsCarriedOnly)
	{
		return PanelUnit;  // a hero of yours is selected (Dota buys for the selected hero you control)
	}
	const FThalassaPlayerStatus Viewer = ThalassaSimQueries::GetPlayerStatus(Sim, Source->GetViewerPlayerId());
	return Viewer.Hero.IsValid() && CanCommandEntity(Viewer.Hero) ? Viewer.Hero : FThalassaEntityHandle{};
}

bool AThalassaPlayerControllerBase::BuyItem(int32 ItemId)
{
	const FThalassaEntityHandle Shopper = GetShopper();
	if (!Shopper.IsValid() || ItemId <= 0)
	{
		return false;
	}
	SendOrder(ThalassaOrders::BuyItem(Shopper, ItemId));
	return true;
}

bool AThalassaPlayerControllerBase::SellItem(int32 Slot)
{
	const FThalassaEntityHandle Shopper = GetShopper();
	if (!Shopper.IsValid() || Slot < 0)
	{
		return false;
	}
	SendOrder(ThalassaOrders::SellItem(Shopper, Slot));
	return true;
}

bool AThalassaPlayerControllerBase::DropItem(int32 Slot, FVector Location)
{
	const FThalassaEntityHandle Hero = GetShopper();
	if (!Hero.IsValid() || Slot < 0)
	{
		return false;
	}
	SendOrder(ThalassaOrders::DropItem(Hero, Slot, Location));
	return true;
}

bool AThalassaPlayerControllerBase::GiveItem(int32 Slot, FThalassaEntityHandle Receiver)
{
	const FThalassaEntityHandle Hero = GetShopper();
	if (!Hero.IsValid() || Slot < 0 || !Receiver.IsValid() || Receiver == Hero)
	{
		return false;
	}
	SendOrder(ThalassaOrders::GiveItem(Hero, Slot, Receiver));
	return true;
}

bool AThalassaPlayerControllerBase::GiveItemToCourier(int32 Slot)
{
	const IThalassaSimSource* Source = ThalassaSimSource::FindActive(GetWorld());
	const thalassa::sim::SimWorld* Sim = Source ? Source->GetPresentedSim() : nullptr;
	const FThalassaPlayerStatus Viewer = ThalassaSimQueries::GetPlayerStatus(Sim, Source ? Source->GetViewerPlayerId() : -1);
	// The courier flies over and takes it; the hero goes on with what it does (the simulation's courier_collect).
	return Viewer.Courier.IsValid() && !Viewer.bCourierDead && CanCommandEntity(Viewer.Courier) && GiveItem(Slot, Viewer.Courier);
}

bool AThalassaPlayerControllerBase::PickUpItem(FThalassaEntityHandle GroundItem)
{
	// The first selected hero you command picks it up (Dota), else the shopper.
	const thalassa::sim::SimWorld* Sim = ThalassaSimSource::FindActiveSim(GetWorld());
	FThalassaEntityHandle Picker;
	for (const FThalassaEntityHandle& Unit : GetCommandableSelection())
	{
		const FThalassaEntityInfo Info = ThalassaSimQueries::GetEntityInfo(Sim, Unit);
		if (Info.Items.Num() > 0 && !Info.bItemsCarriedOnly)  // a hero, not the courier
		{
			Picker = Unit;
			break;
		}
	}
	if (!Picker.IsValid())
	{
		Picker = GetShopper();
	}
	const FThalassaEntityInfo Picked = ThalassaSimQueries::GetEntityInfo(Sim, GroundItem);
	if (!Picker.IsValid() || !(Picked.bIsGroundItem || Picked.bIsRune))
	{
		return false;
	}
	SendOrder(ThalassaOrders::PickUpItem(Picker, GroundItem));
	return true;
}

void AThalassaPlayerControllerBase::OnHudItemAction(EThalassaItemAction Action, int32 Slot)
{
	switch (Action)
	{
	case EThalassaItemAction::Sell: (void)SellItem(Slot); break;
	case EThalassaItemAction::GiveToCourier: (void)GiveItemToCourier(Slot); break;
	case EThalassaItemAction::Drop:
	{
		// Where the hero stands (Dota's context menu drop).
		const FThalassaEntityInfo Hero = ThalassaSimQueries::GetEntityInfo(ThalassaSimSource::FindActiveSim(GetWorld()), GetShopper());
		if (Hero.bValid)
		{
			(void)DropItem(Slot, Hero.Location);
		}
		break;
	}
	}
}

void AThalassaPlayerControllerBase::OnHudItemDraggedToWorld(int32 Slot, FVector2D ScreenPosition)
{
	// The release point, not the cursor: the controller's mouse position is not updated while Slate drags.
	if (MinimapWidget && MinimapWidget->GetVisibility() != ESlateVisibility::Collapsed &&
	    MinimapWidget->GetCachedGeometry().IsUnderLocation(ScreenPosition))
	{
		return;  // released over the minimap
	}
	FVector2D Pixel;
	FVector2D ViewportPosition;
	USlateBlueprintLibrary::AbsoluteToViewport(GetWorld(), ScreenPosition, Pixel, ViewportPosition);
	// Onto a unit of yours that carries items (your courier, another hero): give; else drop on the ground there.
	const AThalassaUnitActor* Unit = GetUnitAtScreenPosition(Pixel);
	if (Unit && !Unit->IsPickup() && CanCommand(*Unit) && Unit->EntityHandle != GetShopper())
	{
		(void)GiveItem(Slot, Unit->EntityHandle);
		return;
	}
	FVector Point;
	if (GetGroundPointAtScreenPosition(Pixel, Point))
	{
		(void)DropItem(Slot, Point);
	}
}

void AThalassaPlayerControllerBase::OnShopKey()
{
	if (HudWidget)
	{
		HudWidget->ToggleShop();
	}
}

void AThalassaPlayerControllerBase::OnSpellbookKey()
{
	if (HudWidget)
	{
		HudWidget->ToggleSpellbook();
	}
}

void AThalassaPlayerControllerBase::OnEscapeKey()
{
	if (HandleEscape())
	{
		return;
	}
	if (HudWidget && HudWidget->IsItemMenuOpen())
	{
		HudWidget->CloseItemMenu();
		return;
	}
	if (AimMode == EThalassaAimMode::None && HudWidget && HudWidget->IsShopOpen())
	{
		HudWidget->SetShopOpen(false);
		return;
	}
	if (AimMode == EThalassaAimMode::None && HudWidget && HudWidget->IsSpellbookOpen())
	{
		HudWidget->SetSpellbookOpen(false);
		return;
	}
	CancelAim();
}

bool AThalassaPlayerControllerBase::ActivateAbility(int32 Slot)
{
	CancelAim();
	const FThalassaEntityInfo Info = ThalassaSimQueries::GetEntityInfo(ThalassaSimSource::FindActiveSim(GetWorld()), PanelUnit);
	if (!bPanelUnitCommandable || !Info.bValid || !Info.Abilities.IsValidIndex(Slot) || Info.Abilities[Slot].AbilityId == 0)
	{
		return false;
	}
	if (Info.Abilities[Slot].Target == EThalassaAbilityTarget::None)
	{
		SendOrder(ThalassaOrders::Cast(PanelUnit, Slot, FThalassaEntityHandle{}, Info.Location));
		return true;
	}
	BeginAim(EThalassaAimMode::Ability, Slot);
	return true;
}

bool AThalassaPlayerControllerBase::ActivateItem(int32 Slot)
{
	CancelAim();
	const FThalassaEntityInfo Info = ThalassaSimQueries::GetEntityInfo(ThalassaSimSource::FindActiveSim(GetWorld()), PanelUnit);
	if (!bPanelUnitCommandable || !Info.bValid || !Info.Items.IsValidIndex(Slot) || !Info.Items[Slot].bHasActive)
	{
		return false;
	}
	if (Info.Items[Slot].Target == EThalassaAbilityTarget::None)
	{
		SendOrder(ThalassaOrders::UseItem(PanelUnit, Slot, FThalassaEntityHandle{}, Info.Location));
		return true;
	}
	BeginAim(EThalassaAimMode::Item, Slot);
	return true;
}

bool AThalassaPlayerControllerBase::LearnAbility(int32 Slot)
{
	if (!bPanelUnitCommandable)
	{
		return false;
	}
	SendOrder(ThalassaOrders::Learn(PanelUnit, Slot));
	return true;
}

bool AThalassaPlayerControllerBase::PutSpellInSlot(int32 BookIndex, int32 Slot)
{
	RefreshPanelUnit();
	if (!bPanelUnitCommandable)
	{
		return false;
	}
	const FThalassaEntityInfo Info = ThalassaSimQueries::GetEntityInfo(ThalassaSimSource::FindActiveSim(GetWorld()), PanelUnit);
	int32 Packed = 0;
	if (!Info.bValid || !ThalassaSpellbook::LoadoutWithSpellInSlot(Info.Spellbook, BookIndex, Slot, Packed))
	{
		return false;
	}
	SendOrder(ThalassaOrders::SetLoadout(PanelUnit, Packed));
	return true;
}

bool AThalassaPlayerControllerBase::MoveItem(int32 FromSlot, int32 ToSlot)
{
	if (!bPanelUnitCommandable || FromSlot == ToSlot)
	{
		return false;
	}
	SendOrder(ThalassaOrders::MoveItem(PanelUnit, FromSlot, ToSlot));
	return true;
}

bool AThalassaPlayerControllerBase::AimedOrderAtCursor()
{
	const EThalassaAimMode Mode = AimMode;
	const int32 Slot = AimSlot;
	const FThalassaEntityHandle Unit = AimUnit;
	CancelAim();
	if ((Mode != EThalassaAimMode::Ability && Mode != EThalassaAimMode::Item) || !Unit.IsValid())
	{
		return false;
	}
	FThalassaEntityHandle Target;
	FVector Point;
	if (!GetCursorAim(Target, Point))
	{
		return false;
	}
	AimAtTree(Unit, Mode == EThalassaAimMode::Item, Slot, Point, Target);
	if (Mode == EThalassaAimMode::Ability)
	{
		SendOrder(ThalassaOrders::Cast(Unit, Slot, Target, Point));
	}
	else
	{
		SendOrder(ThalassaOrders::UseItem(Unit, Slot, Target, Point));
	}
	return true;
}

void AThalassaPlayerControllerBase::OnHudAbilityClicked(int32 Slot)
{
	(void)ActivateAbility(Slot);
}

void AThalassaPlayerControllerBase::OnHudLearnClicked(int32 Slot)
{
	(void)LearnAbility(Slot);
}

void AThalassaPlayerControllerBase::OnHudItemClicked(int32 Slot)
{
	(void)ActivateItem(Slot);
}

void AThalassaPlayerControllerBase::OnHudItemMoved(int32 FromSlot, int32 ToSlot)
{
	(void)MoveItem(FromSlot, ToSlot);
}
