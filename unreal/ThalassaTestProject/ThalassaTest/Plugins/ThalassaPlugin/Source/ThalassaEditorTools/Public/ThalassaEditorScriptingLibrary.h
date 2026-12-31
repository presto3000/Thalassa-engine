#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"

#include "ThalassaEditorScriptingLibrary.generated.h"

class AActor;
class UHierarchicalInstancedStaticMeshComponent;
class UNiagaraSystem;
class USkeletalMesh;
class UStaticMesh;

// UThalassaEditorScriptingLibrary: property access for the editor's asset scripts (Python:
// unreal.ThalassaEditorScriptingLibrary). Python's get_editor_property / set_editor_property only handle types exported
// to scripting; these go through reflection and Unreal's text format (the one of copy / paste in the details panel),
// so they reach any editable property, struct and array, e.g. a Niagara lightweight emitter's modules.
//
// PropertyName is the C++ name of a property of the object's class ("SpawnInfos", "LifetimeDistribution"); for a
// property of a subobject, get the subobject first (Python reaches instanced subobjects such as a stateless
// emitter's "Modules"). Only properties marked editable (EditAnywhere / EditDefaultsOnly / EditInstanceOnly) are
// reached; the others are internal state the asset itself maintains.
UCLASS()
class THALASSAEDITORTOOLS_API UThalassaEditorScriptingLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	// The value of Object's editable property PropertyName as text; empty if there is no such property.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Editor Scripting")
	static FString GetPropertyAsText(UObject* Object, const FString& PropertyName);

	// Sets Object's editable property PropertyName from Text (the format GetPropertyAsText returns) like an edit in
	// the details panel: the object is marked modified and gets PreEditChange / PostEditChangeProperty, so assets
	// that rebuild derived data on an edit (Niagara emitters, materials) do so. False, and nothing changed, if there
	// is no such property or the text does not parse.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Editor Scripting")
	static bool SetPropertyFromText(UObject* Object, const FString& PropertyName, const FString& Text);

	// Skeletal mesh sections (one draw call each, per shadow pass too), for the hero budget of
	// Scripts/create_thalassa_heroes.py; Python has no access to the sections of a LOD.
	// One line per section of LOD LodIndex: "section=<i> material=<slot index> slot=<slot name> triangles=<n>
	// vertices=<n> disabled=<0|1> shadow=<0|1> upto=<GenerateUpToLodIndex>"; empty for a missing mesh / LOD.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Editor Scripting")
	static TArray<FString> DescribeSkeletalMeshSections(USkeletalMesh* Mesh, int32 LodIndex);

	// LOD0 section SectionIndex is kept in generated LODs up to MaxLodIndex and left out of the lower ones (the
	// editor's "Generate Up To"; -1 = every LOD). Takes effect when the LODs are regenerated. False if there is no
	// such section; true without a change when it already has that limit.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Editor Scripting")
	static bool SetSkeletalMeshSectionLodLimit(USkeletalMesh* Mesh, int32 SectionIndex, int32 MaxLodIndex);

	// Section SectionIndex of LOD LodIndex is not drawn (the editor's section "Enabled" check box). False if there
	// is no such section; true without a change when it already is in that state.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Editor Scripting")
	static bool SetSkeletalMeshSectionDisabled(USkeletalMesh* Mesh, int32 LodIndex, int32 SectionIndex, bool bDisabled);

	// What a Niagara system costs, for choosing effects: "system effect_type=<path> fixed_bounds=<0|1> warmup=<s>
	// user=<name:type[=default],...>" (defaults of float / int / bool parameters), then one line per emitter: "emitter=<name> enabled=<0|1> mode=<Default|Stateless>
	// sim=<CPU|GPU> local=<0|1> bounds=<Dynamic|Fixed|Programmable> renderers=<class[(off)],...>" (Light = dynamic lights).
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Editor Scripting")
	static TArray<FString> DescribeNiagaraSystem(UNiagaraSystem* System);

	// Turns on / off every renderer of System's emitters whose class name contains RendererClass ("Light": the
	// dynamic lights many Marketplace effects carry, a per-pixel cost a MOBA's many effects cannot pay), like the
	// renderer's enable check box. Edit a copy of a pack's system, not the pack. Returns how many renderers changed
	// (0: already so), -1 without a system or class name.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Editor Scripting")
	static int32 SetNiagaraRenderersEnabled(UNiagaraSystem* System, const FString& RendererClass, bool bEnabled);

	// Turns on / off every emitter of System whose name contains EmitterName (e.g. a projectile's heavy smoke trail),
	// like the emitter's enable check box; edit a copy, not the pack. Returns how many emitters changed, -1 without a
	// system or name.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Editor Scripting")
	static int32 SetNiagaraEmittersEnabled(UNiagaraSystem* System, const FString& EmitterName, bool bEnabled);

	// Sets the default of System's user parameter Name (with or without "User."; a float or an int, rounded) to
	// Value, like the system's User Parameters panel: e.g. a SlashTrail hit's Alpha_Flare to 0 (no screen-wide flare)
	// or Mixed Magic's Spawn Count. Edit a copy, not the pack. False if there is no such float / int parameter.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Editor Scripting")
	static bool SetNiagaraUserParameter(UNiagaraSystem* System, const FString& Name, float Value);

	// Adds a hierarchical instanced static mesh component drawing Mesh to a level actor (an instance component, saved
	// with the level like one added in the details panel; the actor gets a scene root first if it has none), for the
	// level scripts' thousands of trees and props (Scripts/create_thalassa_dota_map.py): Python cannot add components
	// to a placed actor. Instances are then added from Python (add_instances). Null without an actor or mesh.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Editor Scripting")
	static UHierarchicalInstancedStaticMeshComponent* AddInstancedMeshComponent(AActor* Actor, UStaticMesh* Mesh, FName Name);
};
