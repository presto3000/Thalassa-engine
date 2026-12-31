#include "ThalassaEditorScriptingLibrary.h"

#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "NiagaraEffectType.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraRendererProperties.h"
#include "NiagaraSystem.h"
#include "NiagaraTypes.h"
#include "NiagaraUserRedirectionParameterStore.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogThalassaEditorTools, Log, All);

namespace
{
	FProperty* FindEditableProperty(const UObject* Object, const FString& PropertyName)
	{
		if (!Object || PropertyName.IsEmpty())
		{
			return nullptr;
		}
		FProperty* Property = FindFProperty<FProperty>(Object->GetClass(), *PropertyName);
		if (!Property || !Property->HasAnyPropertyFlags(CPF_Edit))
		{
			UE_LOG(LogThalassaEditorTools, Warning, TEXT("%s has no editable property %s"), *Object->GetPathName(),
			       *PropertyName);
			return nullptr;
		}
		return Property;
	}

	// The parent section SectionIndex of LodIndex (the details panel's sections; chunks follow their parent), or null.
	FSkelMeshSection* FindParentSection(USkeletalMesh* Mesh, int32 LodIndex, int32 SectionIndex, FSkeletalMeshLODModel*& OutLod)
	{
		FSkeletalMeshModel* Model = Mesh ? Mesh->GetImportedModel() : nullptr;
		if (!Model || !Model->LODModels.IsValidIndex(LodIndex) || !Model->LODModels[LodIndex].Sections.IsValidIndex(SectionIndex))
		{
			return nullptr;
		}
		OutLod = &Model->LODModels[LodIndex];
		FSkelMeshSection& Section = OutLod->Sections[SectionIndex];
		return Section.ChunkedParentSectionIndex == INDEX_NONE ? &Section : nullptr;
	}

	// Applies Edit to the parent section and its chunks and stores the result in the section's source user data
	// (what survives a rebuild), like the skeletal mesh editor's section settings.
	template <typename EditFn>
	void EditSection(USkeletalMesh* Mesh, FSkeletalMeshLODModel& Lod, int32 SectionIndex, EditFn&& Edit)
	{
		FScopedSkeletalMeshPostEditChange ScopedPostEditChange(Mesh);
		Mesh->Modify();
		Mesh->PreEditChange(nullptr);
		Edit(Lod.Sections[SectionIndex]);
		for (int32 After = SectionIndex + 1; After < Lod.Sections.Num() && Lod.Sections[After].ChunkedParentSectionIndex == SectionIndex; ++After)
		{
			Edit(Lod.Sections[After]);
		}
		const FSkelMeshSection& Section = Lod.Sections[SectionIndex];
		FSkelMeshSourceSectionUserData& UserData = Lod.UserSectionsData.FindOrAdd(Section.OriginalDataSectionIndex);
		UserData.bDisabled = Section.bDisabled;
		UserData.bCastShadow = Section.bCastShadow;
		UserData.bVisibleInRayTracing = Section.bVisibleInRayTracing;
		UserData.bRecomputeTangent = Section.bRecomputeTangent;
		UserData.RecomputeTangentsVertexMaskChannel = Section.RecomputeTangentsVertexMaskChannel;
		UserData.GenerateUpToLodIndex = Section.GenerateUpToLodIndex;
		UserData.CorrespondClothAssetIndex = Section.CorrespondClothAssetIndex;
		UserData.ClothingData = Section.ClothingData;
	}
}

FString UThalassaEditorScriptingLibrary::GetPropertyAsText(UObject* Object, const FString& PropertyName)
{
	const FProperty* Property = FindEditableProperty(Object, PropertyName);
	if (!Property)
	{
		return FString();
	}
	FString Text;
	Property->ExportText_InContainer(0, Text, Object, Object, Object, PPF_None);
	return Text;
}

bool UThalassaEditorScriptingLibrary::SetPropertyFromText(UObject* Object, const FString& PropertyName, const FString& Text)
{
	FProperty* Property = FindEditableProperty(Object, PropertyName);
	if (!Property)
	{
		return false;
	}
	// Parsed into a scratch value first: a text that does not parse changes nothing.
	void* Scratch = FMemory::Malloc(Property->GetSize(), Property->GetMinAlignment());
	Property->InitializeValue(Scratch);
	Property->CopyCompleteValue(Scratch, Property->ContainerPtrToValuePtr<void>(Object));
	const TCHAR* End = Property->ImportText_Direct(*Text, Scratch, Object, PPF_None);
	const bool bParsed = End != nullptr;
	if (bParsed)
	{
#if WITH_EDITOR
		Object->Modify();
		Object->PreEditChange(Property);
#endif
		Property->CopyCompleteValue(Property->ContainerPtrToValuePtr<void>(Object), Scratch);
#if WITH_EDITOR
		FPropertyChangedEvent Event(Property, EPropertyChangeType::ValueSet);
		Object->PostEditChangeProperty(Event);
#endif
	}
	else
	{
		UE_LOG(LogThalassaEditorTools, Warning, TEXT("%s.%s: cannot parse \"%s\""), *Object->GetPathName(), *PropertyName,
		       *Text);
	}
	Property->DestroyValue(Scratch);
	FMemory::Free(Scratch);
	return bParsed;
}

TArray<FString> UThalassaEditorScriptingLibrary::DescribeSkeletalMeshSections(USkeletalMesh* Mesh, int32 LodIndex)
{
	TArray<FString> Lines;
	const FSkeletalMeshModel* Model = Mesh ? Mesh->GetImportedModel() : nullptr;
	if (!Model || !Model->LODModels.IsValidIndex(LodIndex))
	{
		return Lines;
	}
	const TArray<FSkeletalMaterial>& Materials = Mesh->GetMaterials();
	const TArray<FSkelMeshSection>& Sections = Model->LODModels[LodIndex].Sections;
	for (int32 Index = 0; Index < Sections.Num(); ++Index)
	{
		const FSkelMeshSection& Section = Sections[Index];
		if (Section.ChunkedParentSectionIndex != INDEX_NONE)
		{
			continue;  // a chunk of its parent section, counted there
		}
		uint32 Triangles = 0;
		int32 Vertices = 0;
		for (int32 Part = Index; Part < Sections.Num() && (Part == Index || Sections[Part].ChunkedParentSectionIndex == Index); ++Part)
		{
			Triangles += Sections[Part].NumTriangles;
			Vertices += Sections[Part].NumVertices;
		}
		const FName Slot = Materials.IsValidIndex(Section.MaterialIndex) ? Materials[Section.MaterialIndex].MaterialSlotName : NAME_None;
		Lines.Add(FString::Printf(TEXT("section=%d material=%d slot=%s triangles=%u vertices=%d disabled=%d shadow=%d upto=%d"),
		                          Index, Section.MaterialIndex, *Slot.ToString(), Triangles, Vertices, Section.bDisabled ? 1 : 0,
		                          Section.bCastShadow ? 1 : 0, Section.GenerateUpToLodIndex));
	}
	return Lines;
}

bool UThalassaEditorScriptingLibrary::SetSkeletalMeshSectionLodLimit(USkeletalMesh* Mesh, int32 SectionIndex, int32 MaxLodIndex)
{
	FSkeletalMeshLODModel* Lod = nullptr;
	FSkelMeshSection* Section = FindParentSection(Mesh, 0, SectionIndex, Lod);
	if (!Section || MaxLodIndex < -1 || MaxLodIndex > MAX_int8)
	{
		return false;
	}
	const int8 Limit = static_cast<int8>(MaxLodIndex);
	if (Section->GenerateUpToLodIndex != Limit)
	{
		EditSection(Mesh, *Lod, SectionIndex, [Limit](FSkelMeshSection& Edited) { Edited.GenerateUpToLodIndex = Limit; });
	}
	return true;
}

bool UThalassaEditorScriptingLibrary::SetSkeletalMeshSectionDisabled(USkeletalMesh* Mesh, int32 LodIndex, int32 SectionIndex, bool bDisabled)
{
	FSkeletalMeshLODModel* Lod = nullptr;
	FSkelMeshSection* Section = FindParentSection(Mesh, LodIndex, SectionIndex, Lod);
	if (!Section)
	{
		return false;
	}
	if (Section->bDisabled != bDisabled)
	{
		EditSection(Mesh, *Lod, SectionIndex, [bDisabled](FSkelMeshSection& Edited) { Edited.bDisabled = bDisabled; });
	}
	return true;
}

TArray<FString> UThalassaEditorScriptingLibrary::DescribeNiagaraSystem(UNiagaraSystem* System)
{
	TArray<FString> Lines;
	if (!System)
	{
		return Lines;
	}
	TArray<FNiagaraVariable> UserParameters;
	System->GetExposedParameters().GetUserParameters(UserParameters);
	TArray<FString> User;
	const FNiagaraUserRedirectionParameterStore& Store = System->GetExposedParameters();
	for (const FNiagaraVariable& Parameter : UserParameters)
	{
		FString Entry = Parameter.GetName().ToString() + TEXT(":") + Parameter.GetType().GetName();
		if (Parameter.GetType() == FNiagaraTypeDefinition::GetFloatDef())
		{
			Entry += FString::Printf(TEXT("=%g"), Store.GetParameterValue<float>(Parameter));
		}
		else if (Parameter.GetType() == FNiagaraTypeDefinition::GetIntDef())
		{
			Entry += FString::Printf(TEXT("=%d"), Store.GetParameterValue<int32>(Parameter));
		}
		User.Add(Entry);
	}
	const UNiagaraEffectType* EffectType = System->GetEffectType();
	Lines.Add(FString::Printf(TEXT("system effect_type=%s fixed_bounds=%d warmup=%.2f user=%s"),
	                          EffectType ? *EffectType->GetPathName() : TEXT("None"), System->bFixedBounds ? 1 : 0,
	                          System->GetWarmupTime(), *FString::Join(User, TEXT(","))));
	for (const FNiagaraEmitterHandle& Handle : System->GetEmitterHandles())
	{
		if (Handle.GetEmitterMode() == ENiagaraEmitterMode::Stateless)
		{
			Lines.Add(FString::Printf(TEXT("emitter=%s enabled=%d mode=Stateless"), *Handle.GetName().ToString(), Handle.GetIsEnabled() ? 1 : 0));
			continue;
		}
		const FVersionedNiagaraEmitterData* Data = Handle.GetEmitterData();
		if (!Data)
		{
			continue;
		}
		TArray<FString> Renderers;
		for (const UNiagaraRendererProperties* Renderer : Data->GetRenderers())
		{
			if (Renderer)
			{
				Renderers.Add(Renderer->GetClass()->GetName().Replace(TEXT("Niagara"), TEXT("")).Replace(TEXT("RendererProperties"), TEXT(""))
				              + (Renderer->GetIsEnabled() ? TEXT("") : TEXT("(off)")));
			}
		}
		const TCHAR* Bounds = Data->CalculateBoundsMode == ENiagaraEmitterCalculateBoundMode::Fixed ? TEXT("Fixed")
			: Data->CalculateBoundsMode == ENiagaraEmitterCalculateBoundMode::Dynamic ? TEXT("Dynamic") : TEXT("Programmable");
		Lines.Add(FString::Printf(TEXT("emitter=%s enabled=%d mode=Default sim=%s local=%d bounds=%s renderers=%s"),
		                          *Handle.GetName().ToString(), Handle.GetIsEnabled() ? 1 : 0,
		                          Data->SimTarget == ENiagaraSimTarget::GPUComputeSim ? TEXT("GPU") : TEXT("CPU"),
		                          Data->bLocalSpace ? 1 : 0, Bounds, *FString::Join(Renderers, TEXT(","))));
	}
	return Lines;
}

int32 UThalassaEditorScriptingLibrary::SetNiagaraRenderersEnabled(UNiagaraSystem* System, const FString& RendererClass, bool bEnabled)
{
	if (!System || RendererClass.IsEmpty())
	{
		return -1;
	}
	int32 Changed = 0;
	for (const FNiagaraEmitterHandle& Handle : System->GetEmitterHandles())
	{
		const FVersionedNiagaraEmitterData* Data = Handle.GetEmitterMode() == ENiagaraEmitterMode::Standard ? Handle.GetEmitterData() : nullptr;
		if (!Data)
		{
			continue;
		}
		for (UNiagaraRendererProperties* Renderer : Data->GetRenderers())
		{
			if (Renderer && Renderer->GetIsEnabled() != bEnabled && Renderer->GetClass()->GetName().Contains(RendererClass))
			{
				Renderer->Modify();
				Renderer->SetIsEnabled(bEnabled);
				++Changed;
			}
		}
	}
	if (Changed > 0)
	{
		System->Modify();
		System->RequestCompile(/*bForce=*/false);
		System->WaitForCompilationComplete();
	}
	return Changed;
}

int32 UThalassaEditorScriptingLibrary::SetNiagaraEmittersEnabled(UNiagaraSystem* System, const FString& EmitterName, bool bEnabled)
{
	if (!System || EmitterName.IsEmpty())
	{
		return -1;
	}
	int32 Changed = 0;
	System->Modify();
	for (FNiagaraEmitterHandle& Handle : System->GetEmitterHandles())
	{
		if (Handle.GetIsEnabled() != bEnabled && Handle.GetName().ToString().Contains(EmitterName))
		{
			(void)Handle.SetIsEnabled(bEnabled, *System, /*bRecompileIfChanged=*/false);
			++Changed;
		}
	}
	if (Changed > 0)
	{
		System->RequestCompile(/*bForce=*/false);
		System->WaitForCompilationComplete();
	}
	return Changed;
}

bool UThalassaEditorScriptingLibrary::SetNiagaraUserParameter(UNiagaraSystem* System, const FString& Name, float Value)
{
	if (!System || Name.IsEmpty())
	{
		return false;
	}
	const FString Bare = Name.StartsWith(TEXT("User.")) ? Name.RightChop(5) : Name;
	FNiagaraUserRedirectionParameterStore& Store = System->GetExposedParameters();
	TArray<FNiagaraVariable> UserParameters;
	Store.GetUserParameters(UserParameters);
	for (const FNiagaraVariable& Parameter : UserParameters)
	{
		const FString ParameterName = Parameter.GetName().ToString();
		if (ParameterName != Bare && ParameterName != TEXT("User.") + Bare)
		{
			continue;
		}
		bool bSet = false;
		System->Modify();
		if (Parameter.GetType() == FNiagaraTypeDefinition::GetFloatDef())
		{
			bSet = Store.SetParameterValue(Value, Parameter);
		}
		else if (Parameter.GetType() == FNiagaraTypeDefinition::GetIntDef())
		{
			bSet = Store.SetParameterValue(FMath::RoundToInt32(Value), Parameter);
		}
		return bSet;
	}
	UE_LOG(LogThalassaEditorTools, Warning, TEXT("%s has no user parameter %s"), *System->GetPathName(), *Name);
	return false;
}

UHierarchicalInstancedStaticMeshComponent* UThalassaEditorScriptingLibrary::AddInstancedMeshComponent(AActor* Actor, UStaticMesh* Mesh,
                                                                                                    FName Name)
{
	if (!Actor || !Mesh)
	{
		return nullptr;
	}
	Actor->Modify();
	USceneComponent* Root = Actor->GetRootComponent();
	if (!Root)
	{
		Root = NewObject<USceneComponent>(Actor, TEXT("Root"), RF_Transactional);
		Root->CreationMethod = EComponentCreationMethod::Instance;
		Root->SetMobility(EComponentMobility::Static);
		Actor->SetRootComponent(Root);
		Actor->AddInstanceComponent(Root);
		Root->RegisterComponent();
	}
	const FName Unique = MakeUniqueObjectName(Actor, UHierarchicalInstancedStaticMeshComponent::StaticClass(), Name);
	UHierarchicalInstancedStaticMeshComponent* Component =
		NewObject<UHierarchicalInstancedStaticMeshComponent>(Actor, Unique, RF_Transactional);
	Component->CreationMethod = EComponentCreationMethod::Instance;
	Component->SetStaticMesh(Mesh);
	Component->SetMobility(EComponentMobility::Static);
	Component->SetupAttachment(Root);
	Actor->AddInstanceComponent(Component);
	Component->RegisterComponent();
	return Component;
}
