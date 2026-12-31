// Unreal automation tests for animated units (docs/unit_animation.md): the animation logic (FThalassaUnitAnimState),
// the anim set helpers, every configured unit look (UThalassaPresenterComponent::UnitActorClasses), the hero and creep
// cost budgets, the kits of the Beast, the Wizard and the Arcanist (docs/beast_abilities.md, docs/wizard_abilities.md,
// docs/arcanist_abilities.md) and a local match
// drawn with the first hero model. Run headless:
//   UnrealEditor-Cmd.exe <project>.uproject -ExecCmds="Automation RunTests Thalassa; Quit" -unattended -nullrhi -nosound

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/ThalassaTestFlags.h"
#include "Tests/ThalassaTestWorld.h"

#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInterface.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "UObject/Package.h"

#include "Core/ThalassaSimQueries.h"
#include "NiagaraComponent.h"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/sim_world.hpp"
#include "Local/ThalassaWorldSubsystem.h"
#include "Presentation/ThalassaPresenterComponent.h"
#include "Presentation/ThalassaProjectileActor.h"
#include "Presentation/ThalassaSkeletalUnitActor.h"
#include "Presentation/ThalassaUnitAnimInstance.h"
#include "Presentation/ThalassaUnitAnimSet.h"
#include "Presentation/ThalassaUnitAnimState.h"

namespace ThalassaAnimationTests
{
	constexpr int32 kHeroDef = 101;  // footman: the melee hero drawn by the first hero model
	constexpr int32 kWizardDef = 106;  // wizard: the ranged caster drawn by the Elves Wizard model
	constexpr int32 kArcanistDef = 108;  // arcanist: the spellbook caster, the same model recolored
	constexpr int32 kWaspDef = 130;           // neutral creep: StylizedCreaturesBundle Wasp
	constexpr int32 kSmallDinosaurDef = 131;  // neutral creep: StylizedCreaturesBundle SmallDinosaur

	// The cost budgets of the animated looks, per kind of UnitDef (made by Scripts/create_thalassa_heroes.py, LOOK_KINDS):
	// the most triangles drawn when a unit covers at most this much of the screen, the largest texture its materials
	// sample, the sections (draw calls, again per shadow pass) drawn at the default camera.
	struct FTriangleBudget
	{
		float ScreenSize;
		int32 MaxTriangles;
	};
	struct FLookBudget
	{
		const TCHAR* Name;
		TArrayView<const FTriangleBudget> Triangles;
		int32 MaxTextureSize;
		int32 MaxSections;
	};
	// Heroes (docs/unit_animation.md, "Hero budget"; HERO_LODS / HERO_MAX_TEXTURE_SIZE).
	constexpr FTriangleBudget kHeroTriangles[] = {
		{0.25f, 20000},  // zoomed in (an 11 m camera arm shows the Beast at ~0.23)
		{0.12f, 10000},  // the default camera (32 m arm: ~0.08)
		{0.05f, 3000},   // zoomed out
	};
	// Creeps and every other animated unit (docs/neutral_creeps.md, "Creep budget"; CREEP_LODS /
	// CREEP_MAX_TEXTURE_SIZE): many on screen and small, so a quarter of a hero's texture memory and Dota's ~1-3k
	// triangles at gameplay distances.
	constexpr FTriangleBudget kCreepTriangles[] = {
		{0.12f, 4000},  // zoomed in (a wasp at the closest zoom is ~0.17: the imported model)
		{0.05f, 1500},  // the default camera (a wasp ~0.04, a small dinosaur ~0.06)
	};
	// Draw calls of a hero at the default camera: Beast 3, Wizard 8 after its eyes, eyebrows and an unused part were left
	// to the close LODs. A creep: one material.
	const FLookBudget kHeroBudget{TEXT("hero"), MakeArrayView(kHeroTriangles), 2048, 8};
	const FLookBudget kCreepBudget{TEXT("creep"), MakeArrayView(kCreepTriangles), 1024, 2};
	constexpr float kDefaultCameraScreenSize = 0.12f;  // the largest a unit is at the default camera (32 m arm)

	const FLookBudget& BudgetFor(const thalassa::sim::UnitDef& Def)
	{
		return Def.kind == static_cast<std::uint32_t>(thalassa::sim::components::UnitKind::Hero) ? kHeroBudget : kCreepBudget;
	}

	// The largest dimension a texture is built and cooked at: in the editor its imported size capped by MaxTextureSize
	// (a -nullrhi editor builds no texture resources to measure), in a game the built size.
	int64 BuiltMaxDimension(const UTexture& Texture)
	{
#if WITH_EDITORONLY_DATA
		const int64 Imported = FMath::Max<int64>(Texture.Source.GetSizeX(), Texture.Source.GetSizeY());
		return Texture.MaxTextureSize > 0 ? FMath::Min<int64>(Imported, Texture.MaxTextureSize) : Imported;
#else
		return static_cast<int64>(FMath::Max(Texture.GetSurfaceWidth(), Texture.GetSurfaceHeight()));
#endif
	}

	// The LOD a skeletal mesh is drawn with at a screen size (USkinnedMeshComponent's rule: the highest LOD whose
	// screen size is still at least the current one; no LOD bias).
	int32 LodAtScreenSize(const USkeletalMesh& Mesh, float ScreenSize)
	{
		for (int32 Lod = Mesh.GetLODNum() - 1; Lod > 0; --Lod)
		{
			const FSkeletalMeshLODInfo* Info = Mesh.GetLODInfo(Lod);
			if (Info && ScreenSize <= Info->ScreenSize.Default)
			{
				return Lod;
			}
		}
		return 0;
	}
	constexpr float kTick = 1.0f / 60.0f;

	float WeightOf(const FThalassaAnimLayers& Layers, const UAnimSequence* Sequence)
	{
		float Weight = 0.0f;
		for (const FThalassaAnimLayer& Layer : Layers)
		{
			Weight += Layer.Sequence == Sequence ? Layer.Weight : 0.0f;
		}
		return Weight;
	}

	float TotalWeight(const FThalassaAnimLayers& Layers)
	{
		float Weight = 0.0f;
		for (const FThalassaAnimLayer& Layer : Layers)
		{
			Weight += Layer.Weight;
		}
		return Weight;
	}

	FThalassaAnimLayers GetLayersOf(const FThalassaUnitAnimState& State)
	{
		FThalassaAnimLayers Layers;
		State.GetLayers(Layers);
		return Layers;
	}

	// Seconds of simulated time in Steps frames (a single big step would jump over a blend).
	void AdvanceSteps(FThalassaUnitAnimState& State, float Seconds, int32 Steps)
	{
		for (int32 Step = 0; Step < Steps; ++Step)
		{
			State.Advance(Seconds / static_cast<float>(Steps));
		}
	}

	// Distinct sequence objects to tell the layers apart; their lengths are passed to the state explicitly.
	struct FClips
	{
		UAnimSequence* Idle = NewObject<UAnimSequence>(GetTransientPackage());
		UAnimSequence* Run = NewObject<UAnimSequence>(GetTransientPackage());
		UAnimSequence* Attack = NewObject<UAnimSequence>(GetTransientPackage());
		UAnimSequence* Spell = NewObject<UAnimSequence>(GetTransientPackage());
		UAnimSequence* Death = NewObject<UAnimSequence>(GetTransientPackage());
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaAnimStateLocomotionTest, "Thalassa.Presentation.Animation.Locomotion", kThalassaTestFlags)
bool FThalassaAnimStateLocomotionTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaAnimationTests;
	const FClips Clips;
	FThalassaUnitAnimState::FSettings Settings;  // run 450 cm/s, rates 0.5..2, moving above 30 cm/s, blend 0.15 s
	FThalassaUnitAnimState State;
	State.Reset(Clips.Idle, 2.0f, Clips.Run, 1.0f, Settings);
	FThalassaAnimLayers Layers;

	State.Advance(0.5f);
	State.GetLayers(Layers);
	TestEqual(TEXT("standing: only Idle"), Layers.Num(), 1);
	TestTrue(TEXT("standing: Idle at full weight"), FMath::IsNearlyEqual(WeightOf(Layers, Clips.Idle), 1.0f));
	TestTrue(TEXT("Idle's clock runs"), Layers.Num() == 1 && FMath::IsNearlyEqual(Layers[0].Time, 0.5f) && Layers[0].bLooping);

	State.SetGroundSpeed(20.0f);
	State.Advance(0.5f);
	TestFalse(TEXT("a crowd nudge is not walking"), State.IsMoving());

	State.SetGroundSpeed(225.0f);
	State.Advance(0.075f);
	State.GetLayers(Layers);
	TestTrue(TEXT("half way into Run after half the blend"), FMath::IsNearlyEqual(WeightOf(Layers, Clips.Run), 0.5f, 0.01f));
	TestTrue(TEXT("weights add up to 1 while blending"), FMath::IsNearlyEqual(TotalWeight(Layers), 1.0f, 1.0e-4f));
	TestTrue(TEXT("half the anim's speed: rate 0.5"), FMath::IsNearlyEqual(State.GetRunPlayRate(), 0.5f));
	State.Advance(1.0f);
	State.GetLayers(Layers);
	TestTrue(TEXT("moving: only Run"), Layers.Num() == 1 && Layers[0].Sequence == Clips.Run);

	State.SetGroundSpeed(900.0f);
	State.Advance(0.1f);
	TestTrue(TEXT("twice the anim's speed: rate 2"), FMath::IsNearlyEqual(State.GetRunPlayRate(), 2.0f));
	State.SetGroundSpeed(5000.0f);
	State.Advance(0.1f);
	TestTrue(TEXT("rate clamped to MaxRunPlayRate"), FMath::IsNearlyEqual(State.GetRunPlayRate(), 2.0f));

	State.GetLayers(Layers);
	const float RunTime = Layers.Num() == 1 ? Layers[0].Time : -1.0f;
	State.Advance(0.0f);
	State.GetLayers(Layers);
	TestTrue(TEXT("paused (0 seconds): the pose stays"), Layers.Num() == 1 && Layers[0].Time == RunTime);

	State.SetGroundSpeed(0.0f);
	State.Advance(0.15f);
	State.GetLayers(Layers);
	TestTrue(TEXT("stopped: back to Idle after the blend"), FMath::IsNearlyEqual(WeightOf(Layers, Clips.Idle), 1.0f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaAnimStateActionsTest, "Thalassa.Presentation.Animation.Actions", kThalassaTestFlags)
bool FThalassaAnimStateActionsTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaAnimationTests;
	const FClips Clips;
	FThalassaUnitAnimState::FSettings Settings;  // blend in 0.08 s, out 0.2 s
	FThalassaUnitAnimState State;
	State.Reset(Clips.Idle, 2.0f, Clips.Run, 1.0f, Settings);
	FThalassaAnimLayers Layers;

	// An attack of 1 s at rate 2: blends in, plays, blends out over its last 0.2 s and is gone after 0.5 s.
	State.PlayAction(EThalassaUnitAction::Attack, Clips.Attack, 1.0f, 2.0f);
	TestTrue(TEXT("attacking"), State.GetAction() == EThalassaUnitAction::Attack);
	State.Advance(0.04f);
	State.GetLayers(Layers);
	TestTrue(TEXT("attack half blended in"), FMath::IsNearlyEqual(WeightOf(Layers, Clips.Attack), 0.5f, 0.01f));
	TestTrue(TEXT("weights add up to 1"), FMath::IsNearlyEqual(TotalWeight(Layers), 1.0f, 1.0e-4f));
	State.Advance(0.1f);
	State.GetLayers(Layers);
	TestTrue(TEXT("attack at full weight"), FMath::IsNearlyEqual(WeightOf(Layers, Clips.Attack), 1.0f));
	TestTrue(TEXT("attack plays at its rate"), Layers.Num() == 1 && FMath::IsNearlyEqual(Layers[0].Time, 0.28f, 0.001f) && !Layers[0].bLooping);
	AdvanceSteps(State, 0.2f, 20);  // clip time 0.68: 0.16 s left, blending out since 0.2 s were left
	State.GetLayers(Layers);
	const float Fading = WeightOf(Layers, Clips.Attack);
	TestTrue(TEXT("blending out before its end"), Fading > 0.0f && Fading < 1.0f && WeightOf(Layers, Clips.Idle) > 0.0f);
	TestTrue(TEXT("weights add up to 1 while blending out"), FMath::IsNearlyEqual(TotalWeight(Layers), 1.0f, 1.0e-4f));
	AdvanceSteps(State, 0.2f, 20);
	TestTrue(TEXT("over: back to locomotion"), State.GetAction() == EThalassaUnitAction::None);

	// A cast replacing an attack cross-fades; walking away cancels both.
	State.PlayAction(EThalassaUnitAction::Attack, Clips.Attack, 1.0f, 1.0f);
	State.Advance(0.1f);
	State.PlayAction(EThalassaUnitAction::Cast, Clips.Spell, 1.0f, 1.0f);
	State.Advance(0.04f);
	State.GetLayers(Layers);
	TestTrue(TEXT("cross-fade: both actions drawn"), WeightOf(Layers, Clips.Attack) > 0.0f && WeightOf(Layers, Clips.Spell) > 0.0f);
	TestTrue(TEXT("cross-fade weights add up to 1"), FMath::IsNearlyEqual(TotalWeight(Layers), 1.0f, 1.0e-4f));
	State.SetGroundSpeed(450.0f);
	State.Advance(0.3f);
	TestTrue(TEXT("walking away ends the cast"), State.GetAction() == EThalassaUnitAction::None);

	// AttackCancelled blends the attack out.
	State.SetGroundSpeed(0.0f);
	State.PlayAction(EThalassaUnitAction::Attack, Clips.Attack, 1.0f, 1.0f);
	State.Advance(0.1f);
	State.StopAction();
	State.Advance(0.25f);
	TestTrue(TEXT("a cancelled attack is gone after the blend out"), State.GetAction() == EThalassaUnitAction::None);

	// Walking does not cut an attack before its impact (an attack-move hits while walking): only after it.
	State.SetGroundSpeed(450.0f);
	State.PlayAction(EThalassaUnitAction::Attack, Clips.Attack, 1.0f, 1.0f, /*ImpactTime=*/0.5f);
	AdvanceSteps(State, 0.4f, 40);
	State.GetLayers(Layers);
	TestTrue(TEXT("walking: the swing plays up to its impact"), FMath::IsNearlyEqual(WeightOf(Layers, Clips.Attack), 1.0f));
	AdvanceSteps(State, 0.4f, 40);
	TestTrue(TEXT("walking: the backswing is cut after the impact"), State.GetAction() == EThalassaUnitAction::None);
	State.SetGroundSpeed(0.0f);
	State.Advance(0.2f);

	// A death holds its last pose and nothing replaces it.
	State.PlayAction(EThalassaUnitAction::Death, Clips.Death, 1.5f, 1.0f);
	State.Advance(5.0f);
	State.PlayAction(EThalassaUnitAction::Attack, Clips.Attack, 1.0f, 1.0f);
	State.StopAction();
	State.SetGroundSpeed(450.0f);
	State.Advance(1.0f);
	State.GetLayers(Layers);
	TestTrue(TEXT("dead stays dead"), State.GetAction() == EThalassaUnitAction::Death);
	TestTrue(TEXT("the death's last pose, alone"), Layers.Num() == 1 && Layers[0].Sequence == Clips.Death && Layers[0].Time == 1.5f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaAnimSetTest, "Thalassa.Presentation.Animation.AnimSet", kThalassaTestFlags)
bool FThalassaAnimSetTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaAnimationTests;
	FThalassaAnimClip Clip;
	Clip.ImpactSeconds = 0.3f;
	TestTrue(TEXT("impact on the attack point"), FMath::IsNearlyEqual(UThalassaUnitAnimSet::ImpactPlayRate(Clip, 0.15f, 0.5f, 3.0f), 2.0f));
	TestTrue(TEXT("clamped to the max rate"), FMath::IsNearlyEqual(UThalassaUnitAnimSet::ImpactPlayRate(Clip, 0.05f, 0.5f, 3.0f), 3.0f));
	TestTrue(TEXT("clamped to the min rate"), FMath::IsNearlyEqual(UThalassaUnitAnimSet::ImpactPlayRate(Clip, 2.0f, 0.5f, 3.0f), 0.5f));
	Clip.ImpactSeconds = 0.0f;
	TestEqual(TEXT("no impact time: rate 1"), UThalassaUnitAnimSet::ImpactPlayRate(Clip, 0.15f, 0.5f, 3.0f), 1.0f);

	const FClips Clips;
	UThalassaUnitAnimSet* Set = NewObject<UThalassaUnitAnimSet>(GetTransientPackage());
	TestNull(TEXT("no cast clip at all"), Set->FindCast(201));
	Set->DefaultCast.Sequence = Clips.Spell;
	FThalassaAnimClip Own;
	Own.Sequence = Clips.Attack;
	Set->CastByAbility.Add(205, Own);
	const FThalassaAnimClip* Default = Set->FindCast(201);
	const FThalassaAnimClip* Hammer = Set->FindCast(205);
	TestTrue(TEXT("an ability without its own clip uses the default"), Default && Default->Sequence == Clips.Spell);
	TestTrue(TEXT("an ability with its own clip uses it"), Hammer && Hammer->Sequence == Clips.Attack);
	return true;
}

// Every configured look loads, and every skeletal one is complete: mesh, anim set, and clips of the mesh's skeleton.
// Grows with the hero list in Config/DefaultGame.ini.
// A leap's flight: a looping action that walking does not cut, replaced by the landing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaAnimLeapTest, "Thalassa.Presentation.Animation.Leap", kThalassaTestFlags)
bool FThalassaAnimLeapTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaAnimationTests;
	UAnimSequence* Idle = NewObject<UAnimSequence>();
	UAnimSequence* Run = NewObject<UAnimSequence>();
	UAnimSequence* Loop = NewObject<UAnimSequence>();
	UAnimSequence* Landing = NewObject<UAnimSequence>();
	FThalassaUnitAnimState State;
	State.Reset(Idle, 1.0f, Run, 1.0f, FThalassaUnitAnimState::FSettings());
	State.SetGroundSpeed(1600.0f);  // flying fast
	State.PlayAction(EThalassaUnitAction::Leap, Loop, 0.5f, 1.0f, 0.0f, /*bLoop=*/true);
	AdvanceSteps(State, 2.0f, 120);  // four times the clip's length
	TestEqual(TEXT("the flight loops"), State.GetAction(), EThalassaUnitAction::Leap);
	TestTrue(TEXT("and covers the pose"), WeightOf(GetLayersOf(State), Loop) > 0.99f);
	State.PlayAction(EThalassaUnitAction::Cast, Landing, 0.6f, 1.0f, 0.3f);
	State.SetGroundSpeed(0.0f);
	AdvanceSteps(State, 0.2f, 12);
	TestEqual(TEXT("the landing replaces it"), State.GetAction(), EThalassaUnitAction::Cast);
	TestTrue(TEXT("the flight fades under the landing"), WeightOf(GetLayersOf(State), Loop) < 0.01f);
	TestTrue(TEXT("weights add up to 1"), FMath::IsNearlyEqual(TotalWeight(GetLayersOf(State)), 1.0f, 1.0e-3f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaConfiguredLooksTest, "Thalassa.Presentation.Animation.ConfiguredLooks", kThalassaTestFlags)
bool FThalassaConfiguredLooksTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaAnimationTests;
	const UThalassaPresenterComponent* Defaults = GetDefault<UThalassaPresenterComponent>();
	TestTrue(TEXT("the first hero is configured"),
	         Defaults->UnitActorClasses.ContainsByPredicate([](const FThalassaUnitActorClass& E) { return E.UnitDefId == kHeroDef; }));
	for (const FThalassaUnitActorClass& Entry : Defaults->UnitActorClasses)
	{
		const FString What = FString::Printf(TEXT("UnitDef %d (%s)"), Entry.UnitDefId, *Entry.ActorClass.ToString());
		const UClass* Class = Entry.ActorClass.LoadSynchronous();
		if (!TestNotNull(What + TEXT(" loads"), Class))
		{
			continue;
		}
		const AThalassaSkeletalUnitActor* Look = Cast<AThalassaSkeletalUnitActor>(Class->GetDefaultObject());
		if (!Look)
		{
			continue;  // not an animated look: nothing more to check
		}
		const USkeletalMesh* Mesh = Look->GetSkeletalBody() ? Look->GetSkeletalBody()->GetSkeletalMeshAsset() : nullptr;
		const UThalassaUnitAnimSet* Set = Look->AnimSet;
		if (!TestNotNull(What + TEXT(" has a mesh"), Mesh) || !TestNotNull(What + TEXT(" has an anim set"), Set))
		{
			continue;
		}
		TestTrue(What + TEXT(" is animated by UThalassaUnitAnimInstance"),
		         Look->GetSkeletalBody()->AnimClass == UThalassaUnitAnimInstance::StaticClass());
		TestNotNull(What + TEXT(" Idle"), Set->Idle.Get());
		TestNotNull(What + TEXT(" Run"), Set->Run.Get());
		const thalassa::sim::UnitDef* Def = thalassa::sim::GameData::builtin()->unit(static_cast<std::uint32_t>(Entry.UnitDefId));
		if (!TestNotNull(What + TEXT(" draws a built-in UnitDef"), Def))
		{
			continue;
		}
		// A hero's look has its portrait (the head on the minimap: Scripts/create_thalassa_portraits.py), a square UI
		// texture with a transparent background (checked on its source: -nullrhi builds no platform data).
		if (Def->kind == static_cast<std::uint32_t>(thalassa::sim::components::UnitKind::Hero) &&
		    TestNotNull(What + TEXT(" has a portrait"), Look->Portrait.Get()))
		{
			TestTrue(What + TEXT(" portrait: a UI texture"), Look->Portrait->LODGroup == TEXTUREGROUP_UI);
#if WITH_EDITORONLY_DATA
			const FTextureSource& Source = Look->Portrait->Source;
			TestTrue(What + TEXT(" portrait: square RGBA, its alpha kept"),
			         Source.GetSizeX() > 0 && Source.GetSizeX() == Source.GetSizeY() && Source.GetFormat() == TSF_BGRA8 &&
			         !Look->Portrait->CompressionNoAlpha);
#endif
		}
		// A unit that attacks has attack clips; one that leaves a corpse has death clips (a courier does neither).
		if (Def->attack_damage > 0.0)
		{
			TestTrue(What + TEXT(" has attacks"), !Set->Attacks.IsEmpty());
		}
		if (!Look->bHideOnDeath)
		{
			TestTrue(What + TEXT(" has deaths"), !Set->Deaths.IsEmpty());
		}
		// Every ability of the UnitDef it draws (GameData) has a cast or leap animation and effects, each with a system:
		// its starting abilities and, for a spellbook hero, every spell of its book (any of them can be slotted). A ranged
		// unit's look draws its projectiles (a flight effect with a system).
		TArray<int32> Kit;
		for (const std::uint32_t Id : Def->abilities)
		{
			Kit.AddUnique(static_cast<int32>(Id));
		}
		for (const std::uint32_t Id : Def->spellbook)
		{
			Kit.AddUnique(static_cast<int32>(Id));
		}
		for (const int32 Ability : Kit)
		{
			if (Ability == 0)
			{
				continue;
			}
			TestTrue(What + FString::Printf(TEXT(" animates ability %d"), Ability),
			         Set->FindLeap(Ability) != nullptr || Set->CastByAbility.Contains(Ability));
			const FThalassaAbilityEffects* Effects = Look->AbilityEffects.Find(Ability);
			TestTrue(What + FString::Printf(TEXT(" has effects for ability %d"), Ability), Effects && !Effects->Effects.IsEmpty());
			for (const FThalassaAbilityEffect& Effect : Effects ? Effects->Effects : TArray<FThalassaAbilityEffect>())
			{
				TestNotNull(What + FString::Printf(TEXT(" effect system of ability %d"), Ability), Effect.System.Get());
			}
		}
		if (Entry.UnitDefId == kHeroDef)
		{
			TestNotNull(TEXT("Pounce has leap clips"), Set->FindLeap(212));
		}
		if (Def->attack_kind == thalassa::sim::components::AttackProfile::kRanged)
		{
			const AThalassaProjectileActor* Projectile =
				Look->ProjectileClass ? Cast<AThalassaProjectileActor>(Look->ProjectileClass->GetDefaultObject()) : nullptr;
			if (TestNotNull(What + TEXT(" has an effect projectile look"), Projectile))
			{
				TestTrue(What + TEXT(" projectile flight effect has a system"),
				         Projectile->GetFlightEffect() && Projectile->GetFlightEffect()->GetAsset() != nullptr);
				TestNotNull(What + TEXT(" projectile impact"), Projectile->ImpactEffect.Get());
			}
		}
		for (const TPair<int32, FThalassaLeapAnims>& Leap : Set->LeapByAbility)
		{
			for (const FThalassaAnimClip* Clip : {&Leap.Value.Start, &Leap.Value.End})
			{
				TestTrue(What + TEXT(" leap impact inside its clip"),
				         Clip->Sequence && Clip->ImpactSeconds <= Clip->Sequence->GetPlayLength());
			}
		}

		TArray<const UAnimSequence*> Sequences = {Set->Idle.Get(), Set->Run.Get(), Set->DefaultCast.Sequence.Get()};
		for (const FThalassaAnimClip& Attack : Set->Attacks)
		{
			Sequences.Add(Attack.Sequence.Get());
			TestTrue(What + TEXT(" attack impact inside its clip"),
			         Attack.Sequence && Attack.ImpactSeconds <= Attack.Sequence->GetPlayLength());
		}
		for (const TPair<int32, FThalassaAnimClip>& AbilityClip : Set->CastByAbility)
		{
			Sequences.Add(AbilityClip.Value.Sequence.Get());
		}
		for (const TObjectPtr<UAnimSequence>& Death : Set->Deaths)
		{
			Sequences.Add(Death.Get());
		}
		for (const UAnimSequence* Sequence : Sequences)
		{
			if (Sequence)
			{
				TestTrue(What + TEXT(": ") + Sequence->GetName() + TEXT(" uses the mesh's skeleton"),
				         Sequence->GetSkeleton() == Mesh->GetSkeleton());
			}
		}
	}
	return true;
}

// Every configured animated look is held to the budget of its UnitDef's kind (a hero's or a creep's): at gameplay
// camera distances it draws a reduced LOD, and its materials sample no texture above the budget's size (the model's
// larger sources are capped, not edited).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaLookBudgetTest, "Thalassa.Presentation.Animation.LookBudget", kThalassaTestFlags)
bool FThalassaLookBudgetTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaAnimationTests;
	for (const FThalassaUnitActorClass& Entry : GetDefault<UThalassaPresenterComponent>()->UnitActorClasses)
	{
		const UClass* Class = Entry.ActorClass.LoadSynchronous();
		const AThalassaSkeletalUnitActor* Look = Class ? Cast<AThalassaSkeletalUnitActor>(Class->GetDefaultObject()) : nullptr;
		USkeletalMesh* Mesh = Look && Look->GetSkeletalBody() ? Look->GetSkeletalBody()->GetSkeletalMeshAsset() : nullptr;
		const thalassa::sim::UnitDef* Def = thalassa::sim::GameData::builtin()->unit(static_cast<std::uint32_t>(Entry.UnitDefId));
		if (!Mesh || !Def)
		{
			continue;  // not an animated look of a built-in UnitDef (ConfiguredLooks reports a broken one)
		}
		const FLookBudget& Budget = BudgetFor(*Def);
		const FString What = FString::Printf(TEXT("UnitDef %d (%s, %s budget)"), Entry.UnitDefId, *Mesh->GetName(), Budget.Name);
		const FSkeletalMeshRenderData* RenderData = Mesh->GetResourceForRendering();
		if (!TestNotNull(What + TEXT(" has render data"), RenderData))
		{
			continue;
		}
		// Draw calls: drawn sections at the default camera, and none drawn without a material (it would show the
		// engine's default checker material).
		const TArray<FSkeletalMaterial>& Slots = Mesh->GetMaterials();
		for (int32 Lod = 0; Lod < RenderData->LODRenderData.Num(); ++Lod)
		{
			const FSkeletalMeshLODInfo* Info = Mesh->GetLODInfo(Lod);
			const TArray<FSkelMeshRenderSection>& Sections = RenderData->LODRenderData[Lod].RenderSections;
			int32 Drawn = 0;
			for (int32 Section = 0; Section < Sections.Num(); ++Section)
			{
				if (Sections[Section].bDisabled)
				{
					continue;
				}
				++Drawn;
				int32 Slot = Sections[Section].MaterialIndex;
				if (Info && Info->LODMaterialMap.IsValidIndex(Section) && Info->LODMaterialMap[Section] != INDEX_NONE)
				{
					Slot = Info->LODMaterialMap[Section];
				}
				TestTrue(FString::Printf(TEXT("%s: LOD%d section %d is drawn with a material"), *What, Lod, Section),
				         Slots.IsValidIndex(Slot) && Slots[Slot].MaterialInterface != nullptr);
			}
			if (Lod == LodAtScreenSize(*Mesh, kDefaultCameraScreenSize))
			{
				TestTrue(FString::Printf(TEXT("%s: %d sections drawn at the default camera (LOD%d), budget %d"), *What, Drawn, Lod,
				                         Budget.MaxSections),
				         Drawn <= Budget.MaxSections);
			}
		}
		FString Lods;
		for (int32 Lod = 0; Lod < RenderData->LODRenderData.Num(); ++Lod)
		{
			const FSkeletalMeshLODInfo* Info = Mesh->GetLODInfo(Lod);
			Lods += FString::Printf(TEXT(" LOD%d %d triangles from %.2f;"), Lod, RenderData->LODRenderData[Lod].GetTotalFaces(),
			                        Info ? Info->ScreenSize.Default : -1.0f);
		}
		AddInfo(What + TEXT(":") + Lods);
		TestTrue(What + TEXT(" has generated LODs (run Scripts/create_thalassa_heroes.py)"), Mesh->GetLODNum() > 1);
		for (const FTriangleBudget& Step : Budget.Triangles)
		{
			const int32 Lod = LodAtScreenSize(*Mesh, Step.ScreenSize);
			const int32 Triangles = RenderData->LODRenderData.IsValidIndex(Lod) ? RenderData->LODRenderData[Lod].GetTotalFaces() : 0;
			TestTrue(FString::Printf(TEXT("%s: %d triangles (LOD%d) at screen size %.2f, budget %d"), *What, Triangles, Lod,
			                         Step.ScreenSize, Step.MaxTriangles),
			         Triangles <= Step.MaxTriangles);
		}
		for (const FSkeletalMaterial& Slot : Mesh->GetMaterials())
		{
			// Every texture the material's expressions and parameter overrides name (GetUsedTextures needs compiled
			// shaders, which a -nullrhi run does not have).
			TArray<UTexture*> Textures;
#if WITH_EDITOR
			TSet<const UTexture*> Referenced;
			if (Slot.MaterialInterface)
			{
				Slot.MaterialInterface->GetReferencedTexturesAndOverrides(Referenced);
			}
			for (const UTexture* Texture : Referenced)
			{
				Textures.Add(const_cast<UTexture*>(Texture));
			}
#else
			if (Slot.MaterialInterface)
			{
				for (UObject* Object : Slot.MaterialInterface->GetReferencedTextures())
				{
					Textures.Add(Cast<UTexture>(Object));
				}
			}
#endif
			for (const UTexture* Texture : Textures)
			{
				// The engine's own textures (e.g. T_Default_Normal, a master material's parameter default that the
				// look's material instance overrides) are resident for the engine anyway and are not the look's to cap.
				if (!Texture || Texture->GetPathName().StartsWith(TEXT("/Engine/")))
				{
					continue;
				}
				const int64 Size = BuiltMaxDimension(*Texture);
				AddInfo(FString::Printf(TEXT("%s: %s up to %lld"), *What, *Texture->GetName(), Size));
				TestTrue(FString::Printf(TEXT("%s: texture %s is %lld, budget %d"), *What, *Texture->GetName(), Size,
				                         Budget.MaxTextureSize),
				         Size <= Budget.MaxTextureSize);
			}
		}
	}
	return true;
}

// The Beast's kit drawn: a cast point plays its clip before the cast, the cast plays its effects, a leap flies in its
// loop and lands in its landing clip. (Headless, Niagara spawns nothing: the effects are counted where the actor plays
// them; how they look and that the frenzy's aura ends with the modifier were checked in a window.)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaBeastKitTest, "Thalassa.Presentation.Animation.BeastKit", kThalassaTestFlags)
bool FThalassaBeastKitTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaAnimationTests;
	FThalassaTestWorld Test(TEXT("ThalassaBeastKitTest"));
	UThalassaWorldSubsystem* Local = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	if (!TestNotNull(TEXT("world subsystem"), Local))
	{
		return false;
	}
	AActor* Owner = Test.World->SpawnActor<AActor>();
	UThalassaPresenterComponent* Presenter = NewObject<UThalassaPresenterComponent>(Owner);
	Presenter->RegisterComponent();
	Local->StartMatch(9);
	const FThalassaEntityHandle Beast = Local->SpawnUnitFromDef(kHeroDef, FVector::ZeroVector, 1, 0);
	const FThalassaEntityHandle Foe = Local->SpawnUnitFromDef(104, FVector(250.0, 0.0, 0.0), 0, 1);  // a melee creep
	Local->GrantExperience(Beast, 17500);  // hero level 18
	for (int32 Slot = 0; Slot < 4; ++Slot)
	{
		for (int32 Level = 0; Level < 4; ++Level)
		{
			Local->LearnAbility(Beast, Slot);
		}
	}
	Presenter->Present(*Local);
	AThalassaSkeletalUnitActor* Actor = Cast<AThalassaSkeletalUnitActor>(Presenter->FindActor(Beast));
	if (!TestNotNull(TEXT("the Beast is drawn by its skeletal look"), Actor) || !Actor->AnimSet)
	{
		return false;
	}
	const auto Step = [&](int32 Frames)
	{
		for (int32 Frame = 0; Frame < Frames; ++Frame)
		{
			Local->AdvanceTime(kTick);
			Presenter->Present(*Local);
		}
	};
	// Savage Roar (Q): the cast point plays the roar, the cast spawns its shock rings.
	const FThalassaAnimClip* Roar = Actor->AnimSet->FindCast(210);
	const int32 EffectsBefore = Actor->GetPlayedEffectCount();
	Local->CastAbility(Beast, 0, FThalassaEntityHandle{}, FVector::ZeroVector);
	Step(2);
	TestEqual(TEXT("the cast point plays the cast"), Actor->GetAnimState().GetAction(), EThalassaUnitAction::Cast);
	TestTrue(TEXT("with the roar's clip"), Roar && WeightOf(GetLayersOf(Actor->GetAnimState()), Roar->Sequence) > 0.0f);
	TestEqual(TEXT("no effect before the cast happens"), Actor->GetPlayedEffectCount(), EffectsBefore);
	Step(30);  // past the 0.4 s cast point
	TestEqual(TEXT("the cast plays the roar's effect"), Actor->GetPlayedEffectCount(), EffectsBefore + 1);

	// Primal Frenzy (R): a flash and the aura.
	Local->CastAbility(Beast, 3, FThalassaEntityHandle{}, FVector::ZeroVector);
	Step(25);
	TestEqual(TEXT("the frenzy plays its flash and its aura"), Actor->GetPlayedEffectCount(), EffectsBefore + 3);

	// Pounce (E): flies in its loop, lands in its landing clip.
	Local->CastAbility(Beast, 2, FThalassaEntityHandle{}, FVector(-700.0, 0.0, 0.0));
	bool bFlew = false;
	for (int32 Frame = 0; Frame < 30 && !bFlew; ++Frame)
	{
		Step(1);
		bFlew = Actor->GetAnimState().GetAction() == EThalassaUnitAction::Leap;
	}
	TestTrue(TEXT("the leap flies in its loop"), bFlew);
	TestEqual(TEXT("a kick of dust at the take-off"), Actor->GetPlayedEffectCount(), EffectsBefore + 4);
	Step(40);
	TestEqual(TEXT("and lands in its landing clip"), Actor->GetAnimState().GetAction(), EThalassaUnitAction::Cast);
	TestTrue(TEXT("where it was aimed"), FMath::IsNearlyEqual(Actor->GetActorLocation().X, -700.0, 5.0));
	TestEqual(TEXT("the landing's spikes, dust and radius ring"), Actor->GetPlayedEffectCount(), EffectsBefore + 7);
	(void)Foe;
	return true;
}

// The Wizard's kit drawn (docs/wizard_abilities.md): its attack fires a projectile drawn by its look's ProjectileClass
// (an effect, not the default cube) that plays its impact where it hits and stays a moment for its trail to fade;
// casts play their clip and effects, the blink (a leap without leap clips) its cast clip and an effect at both ends.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaWizardKitTest, "Thalassa.Presentation.Animation.WizardKit", kThalassaTestFlags)
bool FThalassaWizardKitTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaAnimationTests;
	FThalassaTestWorld Test(TEXT("ThalassaWizardKitTest"));
	UThalassaWorldSubsystem* Local = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	if (!TestNotNull(TEXT("world subsystem"), Local))
	{
		return false;
	}
	AActor* Owner = Test.World->SpawnActor<AActor>();
	UThalassaPresenterComponent* Presenter = NewObject<UThalassaPresenterComponent>(Owner);
	Presenter->RegisterComponent();
	Local->StartMatch(10);
	const FThalassaEntityHandle Wizard = Local->SpawnUnitFromDef(kWizardDef, FVector::ZeroVector, 1, 0);
	const FThalassaEntityHandle Foe = Local->SpawnUnitFromDef(104, FVector(500.0, 0.0, 0.0), 0, 1);  // a melee creep, 5 m
	Local->GrantExperience(Wizard, 17500);
	for (int32 Slot = 0; Slot < 4; ++Slot)
	{
		for (int32 Level = 0; Level < 4; ++Level)
		{
			Local->LearnAbility(Wizard, Slot);
		}
	}
	Presenter->Present(*Local);
	AThalassaSkeletalUnitActor* Actor = Cast<AThalassaSkeletalUnitActor>(Presenter->FindActor(Wizard));
	if (!TestNotNull(TEXT("the Wizard is drawn by its skeletal look"), Actor) || !Actor->AnimSet ||
	    !TestNotNull(TEXT("its look names a projectile look"), Actor->ProjectileClass.Get()))
	{
		return false;
	}
	const auto Step = [&](int32 Frames)
	{
		for (int32 Frame = 0; Frame < Frames; ++Frame)
		{
			Local->AdvanceTime(kTick);
			Presenter->Present(*Local);
		}
	};

	// The attack: a bolt drawn by the projectile look, its impact at the hit, then it fades out.
	Local->IssueAttack(Wizard, Foe, 600.0f);
	TWeakObjectPtr<AThalassaProjectileActor> Bolt;
	for (int32 Frame = 0; Frame < 60 && !Bolt.IsValid(); ++Frame)
	{
		Step(1);
		for (AThalassaUnitActor* Drawn : Presenter->GetVisibleActors())
		{
			if (Drawn->bIsProjectile)
			{
				TestTrue(TEXT("the bolt uses the Wizard's projectile look"), Drawn->GetClass() == Actor->ProjectileClass.Get());
				Bolt = Cast<AThalassaProjectileActor>(Drawn);
			}
		}
	}
	if (!TestTrue(TEXT("the attack fired a bolt"), Bolt.IsValid()))
	{
		return false;
	}
	const FThalassaEntityHandle BoltEntity = Bolt->EntityHandle;
	for (int32 Frame = 0; Frame < 60 && Bolt.IsValid() && Bolt->GetPlayedImpactCount() == 0; ++Frame)
	{
		Step(1);
	}
	TestTrue(TEXT("its impact played where it hit"), Bolt.IsValid() && Bolt->GetPlayedImpactCount() == 1);
	TestTrue(TEXT("and it stays a moment for its trail to fade"), Bolt.IsValid() && Bolt->GetLifeSpan() > 0.0f);
	TestNull(TEXT("no longer presented"), Presenter->FindActor(BoltEntity));

	// Lightning Strike (Q): the wind-up plays its clip and the charge effect, the cast the strike.
	// (The cast ends the attack order: a caster stops to wind up.)
	const int32 EffectsBefore = Actor->GetPlayedEffectCount();
	Local->CastAbility(Wizard, 0, Foe, FVector::ZeroVector);
	Step(3);
	const FThalassaAnimClip* Lightning = Actor->AnimSet->FindCast(214);
	TestEqual(TEXT("the cast point plays the cast"), Actor->GetAnimState().GetAction(), EThalassaUnitAction::Cast);
	TestTrue(TEXT("with Lightning Strike's clip"), Lightning && WeightOf(GetLayersOf(Actor->GetAnimState()), Lightning->Sequence) > 0.0f);
	TestEqual(TEXT("the charge plays at the start of the wind-up"), Actor->GetPlayedEffectCount(), EffectsBefore + 1);
	Step(20);  // past the 0.3 s cast point
	TestEqual(TEXT("the strike plays at the cast"), Actor->GetPlayedEffectCount(), EffectsBefore + 2);

	// Blink (E): its cast clip (no leap clips), a burst where it leaves and where it lands.
	Local->CastAbility(Wizard, 2, FThalassaEntityHandle{}, FVector(-800.0, 0.0, 0.0));
	Step(20);
	TestTrue(TEXT("it blinked where it was aimed"), FMath::IsNearlyEqual(Actor->GetActorLocation().X, -800.0, 5.0));
	TestEqual(TEXT("a burst at both ends"), Actor->GetPlayedEffectCount(), EffectsBefore + 4);
	return true;
}

// The Arcanist drawn (docs/arcanist_abilities.md): the Wizard's model in its own colors (material overrides), and its
// starting spells play their effects: Arcane Missile a charge at the wind-up and a hit at the target, Frost Nova a
// charge, a burst and its radius ring, Starfall a charge, the blast and its ring where it was aimed.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaArcanistKitTest, "Thalassa.Presentation.Animation.ArcanistKit", kThalassaTestFlags)
bool FThalassaArcanistKitTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaAnimationTests;
	FThalassaTestWorld Test(TEXT("ThalassaArcanistKitTest"));
	UThalassaWorldSubsystem* Local = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	if (!TestNotNull(TEXT("world subsystem"), Local))
	{
		return false;
	}
	AActor* Owner = Test.World->SpawnActor<AActor>();
	UThalassaPresenterComponent* Presenter = NewObject<UThalassaPresenterComponent>(Owner);
	Presenter->RegisterComponent();
	Local->StartMatch(11);
	const FThalassaEntityHandle Arcanist = Local->SpawnUnitFromDef(kArcanistDef, FVector::ZeroVector, 1, 0);
	const FThalassaEntityHandle Foe = Local->SpawnUnitFromDef(104, FVector(500.0, 0.0, 0.0), 0, 1);  // a melee creep, 5 m
	Local->GrantExperience(Arcanist, 17500);
	for (int32 Slot = 0; Slot < 4; ++Slot)
	{
		for (int32 Level = 0; Level < 4; ++Level)
		{
			Local->LearnAbility(Arcanist, Slot);
		}
	}
	Presenter->Present(*Local);
	AThalassaSkeletalUnitActor* Actor = Cast<AThalassaSkeletalUnitActor>(Presenter->FindActor(Arcanist));
	if (!TestNotNull(TEXT("the Arcanist is drawn by its skeletal look"), Actor) || !Actor->GetSkeletalBody())
	{
		return false;
	}
	// Recolored: the robe (slot 4) is drawn with the look's own material, not the model's.
	const USkeletalMeshComponent* Body = Actor->GetSkeletalBody();
	const USkeletalMesh* Mesh = Body->GetSkeletalMeshAsset();
	TestTrue(TEXT("its robe has its own material"), Mesh && Mesh->GetMaterials().IsValidIndex(4) && Body->GetMaterial(4) != nullptr &&
	                                                    Body->GetMaterial(4) != Mesh->GetMaterials()[4].MaterialInterface);
	const auto Step = [&](int32 Frames)
	{
		for (int32 Frame = 0; Frame < Frames; ++Frame)
		{
			Local->AdvanceTime(kTick);
			Presenter->Present(*Local);
		}
	};

	// Arcane Missile (Q, 0.3 s cast point).
	const int32 EffectsBefore = Actor->GetPlayedEffectCount();
	Local->CastAbility(Arcanist, 0, Foe, FVector::ZeroVector);
	Step(3);
	TestEqual(TEXT("the missile's charge plays at the start of the wind-up"), Actor->GetPlayedEffectCount(), EffectsBefore + 1);
	Step(30);
	TestEqual(TEXT("and its hit at the cast"), Actor->GetPlayedEffectCount(), EffectsBefore + 2);

	// Frost Nova (W, 0.45 s): charge, burst, ring.
	Local->CastAbility(Arcanist, 1, FThalassaEntityHandle{}, FVector::ZeroVector);
	Step(40);
	TestEqual(TEXT("the nova's charge, burst and ring"), Actor->GetPlayedEffectCount(), EffectsBefore + 5);

	// Starfall (R, 0.75 s) at a point 6 m away: charge, blast, ring.
	Local->CastAbility(Arcanist, 3, FThalassaEntityHandle{}, FVector(-600.0, 0.0, 0.0));
	Step(60);
	TestEqual(TEXT("Starfall's charge, blast and area"), Actor->GetPlayedEffectCount(), EffectsBefore + 8);
	TestEqual(TEXT("the cast ended the wind-up's charge"), Actor->GetActiveWindUpEffectCount(), 0);

	// A wind-up cut short (a move order during Frost Nova's 0.45 s): its charge goes at once, it does not linger where
	// the Arcanist stood (owner's report on Starfall, 2026-11-27). Headless (-nullrhi) Niagara spawns no component, so
	// the charge itself cannot be seen here: what is checked is that nothing is held after the interruption and no cast
	// effect plays.
	Step(60 * 15);  // the nova's cooldown
	Local->CastAbility(Arcanist, 1, FThalassaEntityHandle{}, FVector::ZeroVector);
	Step(3);
	TestEqual(TEXT("the nova's wind-up played its charge"), Actor->GetPlayedEffectCount(), EffectsBefore + 9);
	Local->MoveUnitTo(Arcanist, FVector(0.0, 800.0, 0.0), 600.0f);
	Step(2);
	TestEqual(TEXT("interrupted: the charge is gone"), Actor->GetActiveWindUpEffectCount(), 0);
	TestEqual(TEXT("and no cast effects played"), Actor->GetPlayedEffectCount(), EffectsBefore + 9);
	return true;
}

// A local match drawn with the configured hero look: two heroes fight; the attacker turns to its target and plays an
// attack, the loser plays a death and stays as a corpse.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaHeroLookMatchTest, "Thalassa.Presentation.Animation.HeroMatch", kThalassaTestFlags)
bool FThalassaHeroLookMatchTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaAnimationTests;
	FThalassaTestWorld Test(TEXT("ThalassaHeroLookMatchTest"));
	UThalassaWorldSubsystem* Local = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	if (!TestNotNull(TEXT("world subsystem"), Local))
	{
		return false;
	}
	AActor* Owner = Test.World->SpawnActor<AActor>();
	UThalassaPresenterComponent* Presenter = NewObject<UThalassaPresenterComponent>(Owner);  // config: UnitActorClasses
	Presenter->RegisterComponent();

	Local->StartMatch(7);
	const FThalassaEntityHandle Attacker = Local->SpawnUnitFromDef(kHeroDef, FVector::ZeroVector, 1, 0);
	const FThalassaEntityHandle Victim = Local->SpawnUnitFromDef(kHeroDef, FVector(0.0, 200.0, 0.0), 2, 1);  // to its left (+Y)
	Presenter->Present(*Local);
	AThalassaSkeletalUnitActor* AttackerActor = Cast<AThalassaSkeletalUnitActor>(Presenter->FindActor(Attacker));
	AThalassaSkeletalUnitActor* VictimActor = Cast<AThalassaSkeletalUnitActor>(Presenter->FindActor(Victim));
	if (!TestNotNull(TEXT("the hero is drawn by its configured skeletal look"), AttackerActor) || !VictimActor)
	{
		return false;
	}
	const USkeletalMeshComponent* Body = AttackerActor->GetSkeletalBody();
	TestTrue(TEXT("the native anim instance runs"), Body && Cast<UThalassaUnitAnimInstance>(Body->GetAnimInstance()) != nullptr);
	TestFalse(TEXT("a skeletal look keeps its corpse"), AttackerActor->bHideOnDeath);

	Local->IssueAttack(Attacker, Victim, 0.0f);
	bool bAttacked = false;
	for (int32 Frame = 0; Frame < 120 && !bAttacked; ++Frame)
	{
		Local->AdvanceTime(kTick);
		Presenter->Present(*Local);
		bAttacked = AttackerActor->GetAnimState().GetAction() == EThalassaUnitAction::Attack;
	}
	TestTrue(TEXT("AttackStarted plays an attack"), bAttacked);
	for (int32 Frame = 0; Frame < 12; ++Frame)  // 0.2 s: the default turn rate turns 180 degrees
	{
		Local->AdvanceTime(kTick);
		Presenter->Present(*Local);
	}
	const FVector ToVictim = (VictimActor->GetActorLocation() - AttackerActor->GetActorLocation()).GetSafeNormal2D();
	TestTrue(TEXT("the attacker turned to its target"), FVector::DotProduct(AttackerActor->GetActorForwardVector(), ToVictim) > 0.99);

	// Fight to the death (both attack: the defender fights back on its own).
	const TWeakObjectPtr<AThalassaSkeletalUnitActor> Actors[] = {AttackerActor, VictimActor};
	AThalassaSkeletalUnitActor* Dead = nullptr;
	for (int32 Frame = 0; Frame < 60 * 120 && !Dead; ++Frame)
	{
		Local->AdvanceTime(kTick);
		Presenter->Present(*Local);
		for (const TWeakObjectPtr<AThalassaSkeletalUnitActor>& Actor : Actors)
		{
			if (Actor.IsValid() && Actor->GetAnimState().GetAction() == EThalassaUnitAction::Death)
			{
				Dead = Actor.Get();
			}
		}
	}
	if (!TestNotNull(TEXT("a hero died and plays its death"), Dead))
	{
		return false;
	}
	for (int32 Frame = 0; Frame < 5; ++Frame)  // the entity may outlive its UnitDied event by a tick
	{
		Local->AdvanceTime(kTick);
		Presenter->Present(*Local);
	}
	TestNull(TEXT("its entity's actor is retired from the presenter"), Presenter->FindActor(Dead->EntityHandle));
	TestFalse(TEXT("the corpse stays visible"), Dead->IsHidden());
	TestFalse(TEXT("the corpse catches no clicks"), Dead->GetActorEnableCollision());
	TestTrue(TEXT("the corpse goes after CorpseSeconds"), Dead->GetLifeSpan() > 0.0f);
	TestTrue(TEXT("the corpse plays its death on its own"), Dead->IsActorTickEnabled());
	return true;
}

// Neutral creeps (docs/neutral_creeps.md): a wasp and a small dinosaur on the neutral team are drawn by their configured
// creep looks, seen as neutral by a player, leave the heroes standing next to them alone, and sting / bite the heroes
// of both teams once those attack them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaNeutralCreepLooksTest, "Thalassa.Presentation.Animation.NeutralCreeps", kThalassaTestFlags)
bool FThalassaNeutralCreepLooksTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaAnimationTests;
	FThalassaTestWorld Test(TEXT("ThalassaNeutralCreepLooksTest"));
	UThalassaWorldSubsystem* Local = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	if (!TestNotNull(TEXT("world subsystem"), Local))
	{
		return false;
	}
	AActor* Owner = Test.World->SpawnActor<AActor>();
	UThalassaPresenterComponent* Presenter = NewObject<UThalassaPresenterComponent>(Owner);  // config: UnitActorClasses
	Presenter->RegisterComponent();

	constexpr int32 kNeutral = thalassa::sim::components::kNeutralTeam;
	Local->StartMatch(13);
	const FThalassaEntityHandle Wasp = Local->SpawnUnitFromDef(kWaspDef, FVector::ZeroVector, 0, kNeutral);
	const FThalassaEntityHandle Dinosaur = Local->SpawnUnitFromDef(kSmallDinosaurDef, FVector(800.0, 0.0, 0.0), 0, kNeutral);
	const FThalassaEntityHandle Radiant = Local->SpawnUnitFromDef(kHeroDef, FVector(0.0, 200.0, 0.0), 1, 0);  // next to the wasp
	const FThalassaEntityHandle Dire = Local->SpawnUnitFromDef(kHeroDef, FVector(800.0, 200.0, 0.0), 2, 1);   // next to the dinosaur
	Presenter->Present(*Local);

	const struct
	{
		FThalassaEntityHandle Entity;
		const TCHAR* Look;
	} Creeps[] = {{Wasp, TEXT("BP_Creep_Wasp_C")}, {Dinosaur, TEXT("BP_Creep_SmallDinosaur_C")}};
	TArray<AThalassaSkeletalUnitActor*> Actors;
	for (const auto& Creep : Creeps)
	{
		AThalassaSkeletalUnitActor* Actor = Cast<AThalassaSkeletalUnitActor>(Presenter->FindActor(Creep.Entity));
		if (!TestNotNull(FString::Printf(TEXT("%s draws the creep"), Creep.Look), Actor))
		{
			return false;
		}
		TestEqual(TEXT("the configured creep look"), Actor->GetClass()->GetName(), FString(Creep.Look));
		int32 CreepOwner = -1;
		int32 CreepTeam = 0;
		TestTrue(TEXT("ownership known"), ThalassaSimQueries::GetOwnership(Local->GetPresentedSim(), Creep.Entity, CreepOwner, CreepTeam));
		TestEqual(TEXT("on the neutral team"), CreepTeam, kNeutral);
		TestTrue(TEXT("a player sees it as neutral"),
		         ThalassaSimQueries::GetViewerRelation(CreepOwner, CreepTeam, 1, 0) == EThalassaViewerRelation::Neutral);
		Actors.Add(Actor);
	}

	TArray<bool> Attacked = {false, false};
	for (int32 Frame = 0; Frame < 120; ++Frame)  // calm: nobody starts a fight
	{
		Local->AdvanceTime(kTick);
		Presenter->Present(*Local);
		for (int32 Index = 0; Index < Actors.Num(); ++Index)
		{
			Attacked[Index] = Attacked[Index] || Actors[Index]->GetAnimState().GetAction() == EThalassaUnitAction::Attack;
		}
	}
	TestFalse(TEXT("calm neutrals attack nobody"), Attacked.Contains(true));
	Local->IssueAttack(Radiant, Wasp, 0.0f);
	Local->IssueAttack(Dire, Dinosaur, 0.0f);
	for (int32 Frame = 0; Frame < 240 && Attacked.Contains(false); ++Frame)
	{
		Local->AdvanceTime(kTick);
		Presenter->Present(*Local);
		for (int32 Index = 0; Index < Actors.Num(); ++Index)
		{
			Attacked[Index] = Attacked[Index] || Actors[Index]->GetAnimState().GetAction() == EThalassaUnitAction::Attack;
		}
	}
	TestTrue(TEXT("the wasp stings the team 0 hero"), Attacked[0]);
	TestTrue(TEXT("the small dinosaur bites the team 1 hero"), Attacked[1]);
	return true;
}

// The owner's report (2026-11-04): a hero sent past an enemy hero must not attack it on the way (Dota: a move order
// walks past enemies); the enemy, standing, attacks it, and every hit it lands shows its swing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaHeroWalkPastTest, "Thalassa.Presentation.Animation.WalkPastEnemy", kThalassaTestFlags)
bool FThalassaHeroWalkPastTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaAnimationTests;
	FThalassaTestWorld Test(TEXT("ThalassaHeroWalkPastTest"));
	UThalassaWorldSubsystem* Local = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	if (!TestNotNull(TEXT("world subsystem"), Local))
	{
		return false;
	}
	AActor* Owner = Test.World->SpawnActor<AActor>();
	UThalassaPresenterComponent* Presenter = NewObject<UThalassaPresenterComponent>(Owner);
	Presenter->RegisterComponent();

	Local->StartMatch(11);
	const FThalassaEntityHandle Walker = Local->SpawnUnitFromDef(kHeroDef, FVector::ZeroVector, 1, 0);
	const FThalassaEntityHandle Enemy = Local->SpawnUnitFromDef(kHeroDef, FVector(1000.0, 120.0, 0.0), 2, 1);
	Local->MoveUnitTo(Walker, FVector(2500.0, 0.0, 0.0), 0.0f);  // passes 1.2 m from the enemy (range 2.5 m)
	Presenter->Present(*Local);
	const AThalassaSkeletalUnitActor* WalkerActor = Cast<AThalassaSkeletalUnitActor>(Presenter->FindActor(Walker));
	const AThalassaSkeletalUnitActor* EnemyActor = Cast<AThalassaSkeletalUnitActor>(Presenter->FindActor(Enemy));
	if (!TestNotNull(TEXT("both heroes drawn"), WalkerActor) || !EnemyActor)
	{
		return false;
	}

	bool bWalkerAttacked = false;
	bool bEnemyAttacked = false;
	for (int32 Frame = 0; Frame < 60 * 6; ++Frame)
	{
		Local->AdvanceTime(kTick);
		Presenter->Present(*Local);
		bWalkerAttacked |= WalkerActor->GetAnimState().GetAction() == EThalassaUnitAction::Attack;
		bEnemyAttacked |= EnemyActor->GetAnimState().GetAction() == EThalassaUnitAction::Attack;
	}
	float EnemyHealth = 0.0f;
	float EnemyMaxHealth = 0.0f;
	(void)ThalassaSimQueries::GetHealth(Local->GetPresentedSim(), Enemy, EnemyHealth, EnemyMaxHealth);
	TestFalse(TEXT("the walker never starts an attack"), bWalkerAttacked);
	TestTrue(TEXT("the walker did not hurt the enemy"), EnemyMaxHealth > 0.0f && EnemyHealth == EnemyMaxHealth);
	TestTrue(TEXT("the standing enemy attacks the hero walking past, with its animation"), bEnemyAttacked);
	TestTrue(TEXT("the walker arrived"), Local->GetEntityTransform(Walker).GetLocation().X > 2400.0);
	return true;
}

// Attack-move (Dota's A + click): the hero sent past the same enemy stops, fights it standing (every swing drawn while
// it stands) and hurts it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaHeroAttackMoveTest, "Thalassa.Presentation.Animation.AttackMoveFights", kThalassaTestFlags)
bool FThalassaHeroAttackMoveTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaAnimationTests;
	FThalassaTestWorld Test(TEXT("ThalassaHeroAttackMoveTest"));
	UThalassaWorldSubsystem* Local = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	if (!TestNotNull(TEXT("world subsystem"), Local))
	{
		return false;
	}
	AActor* Owner = Test.World->SpawnActor<AActor>();
	UThalassaPresenterComponent* Presenter = NewObject<UThalassaPresenterComponent>(Owner);
	Presenter->RegisterComponent();

	Local->StartMatch(13);
	const FThalassaEntityHandle Walker = Local->SpawnUnitFromDef(kHeroDef, FVector::ZeroVector, 1, 0);
	// 3 m to the side of the path: beyond the 2.5 m attack range, within the hero's 8 m acquisition range.
	const FThalassaEntityHandle Enemy = Local->SpawnUnitFromDef(kHeroDef, FVector(1000.0, 300.0, 0.0), 2, 1);
	Local->AdvanceTime(kTick);
	TestEqual(TEXT("one attack-move order"), Local->IssueGroupMove({Walker}, FVector(2500.0, 0.0, 0.0), 0.0f, 120.0f, /*bAttackMove=*/true), 1);
	const thalassa::sim::SimWorld* Sim = Local->GetPresentedSim();
	TestTrue(TEXT("the order is an attack-move"), Sim && Sim->world().has<thalassa::sim::components::AttackMove>(Walker.ToEntity()));
	Presenter->Present(*Local);
	const AThalassaSkeletalUnitActor* WalkerActor = Cast<AThalassaSkeletalUnitActor>(Presenter->FindActor(Walker));
	if (!TestNotNull(TEXT("the walker is drawn"), WalkerActor))
	{
		return false;
	}

	bool bSwungStanding = false;
	bool bSwungWalking = false;
	for (int32 Frame = 0; Frame < 60 * 3; ++Frame)
	{
		Local->AdvanceTime(kTick);
		Presenter->Present(*Local);
		const FThalassaUnitAnimState& State = WalkerActor->GetAnimState();
		if (State.GetAction() == EThalassaUnitAction::Attack)
		{
			(State.IsMoving() ? bSwungWalking : bSwungStanding) = true;
		}
	}
	float EnemyHealth = 0.0f;
	float EnemyMaxHealth = 0.0f;
	(void)ThalassaSimQueries::GetHealth(Local->GetPresentedSim(), Enemy, EnemyHealth, EnemyMaxHealth);
	TestTrue(TEXT("the walker stopped and swung standing"), bSwungStanding);
	TestFalse(TEXT("it never swung while walking"), bSwungWalking);
	TestTrue(TEXT("it hurt the enemy"), EnemyHealth < EnemyMaxHealth);
	return true;
}

// A skeletal look whose entity leaves without a UnitDied (a new match here; a replay seek or a network correction in
// play) leaves no corpse: it goes like any other actor.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaHeroLookGoneTest, "Thalassa.Presentation.Animation.GoneWithoutDeath", kThalassaTestFlags)
bool FThalassaHeroLookGoneTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaAnimationTests;
	FThalassaTestWorld Test(TEXT("ThalassaHeroLookGoneTest"));
	UThalassaWorldSubsystem* Local = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	if (!TestNotNull(TEXT("world subsystem"), Local))
	{
		return false;
	}
	AActor* Owner = Test.World->SpawnActor<AActor>();
	UThalassaPresenterComponent* Presenter = NewObject<UThalassaPresenterComponent>(Owner);
	Presenter->RegisterComponent();

	Local->StartMatch(3);
	const FThalassaEntityHandle Hero = Local->SpawnUnitFromDef(kHeroDef, FVector::ZeroVector, 1, 0);
	Presenter->Present(*Local);
	const TWeakObjectPtr<AThalassaSkeletalUnitActor> Actor = Cast<AThalassaSkeletalUnitActor>(Presenter->FindActor(Hero));
	if (!TestTrue(TEXT("the hero has its skeletal look"), Actor.IsValid()))
	{
		return false;
	}
	Local->StartMatch(4);  // a world without the hero, and no UnitDied for it
	Presenter->Present(*Local);
	TestTrue(TEXT("no corpse without a death: the actor is destroyed"), !Actor.IsValid() || Actor->IsActorBeingDestroyed());
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
