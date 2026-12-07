// Fill out your copyright notice in the Description page of Project Settings.


#include "ReEnvEditorLibrary.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"

#if WITH_EDITOR
#include "Engine/SCS_Node.h"
#include "Engine/InheritableComponentHandler.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "BlueprintCompilationManager.h"
#include "FileHelpers.h"
#include "Kismet2/CompilerResultsLog.h"
#endif
///Private Functions

#if WITH_EDITOR
UActorComponent* GetOrCreateActualComponentTemplate(USCS_Node* Node, UBlueprintGeneratedClass* ActualBPGC)
{
	UActorComponent* OverridenComponentTemplate = nullptr;
	static const FBoolConfigValueHelper EnableInheritableComponents(TEXT("Kismet"), TEXT("bEnableInheritableComponents"), GEngineIni);
	if (EnableInheritableComponents)
	{
		const USimpleConstructionScript* SCS = Node->GetSCS();
		if (SCS != ActualBPGC->SimpleConstructionScript)
		{
			const FComponentKey ComponentKey(Node);
			UInheritableComponentHandler* InheritableComponentHandler = ActualBPGC->GetInheritableComponentHandler();
			if (InheritableComponentHandler)
			{
				OverridenComponentTemplate = InheritableComponentHandler->GetOverridenComponentTemplate(ComponentKey);
				if (!OverridenComponentTemplate)
				{
					OverridenComponentTemplate = InheritableComponentHandler->CreateOverridenComponentTemplate(ComponentKey);
				}
			}
			else
			{
				UE_LOG(LogTemp, Warning, TEXT("Invalid InheritableComponentHandler!"));
				return nullptr;
			}
		}
	}
	return OverridenComponentTemplate ? OverridenComponentTemplate : ToRawPtr(Node->ComponentTemplate);
}

///Private Functions


bool UReEnvEditorLibrary::AddSceneComponentToBlueprintActor(
	USceneComponent*& NewComponentTemplate,
	UObject* Context, TSubclassOf<USceneComponent> ComponentClass, const FTransform& RelativeTransform,
	FName ComponentName, FName ParentName)
{
	NewComponentTemplate = nullptr;
	//Context->GeneratedClass->GetDefaultObject()

	UBlueprint* Blueprint = Cast<UBlueprint>(Context);
	if (Blueprint == nullptr || ComponentClass == nullptr)
	{
		UE_LOG(LogTemp, Warning, TEXT("Invalid blueprint context!"));
		return false;
	}

	const AActor* ActorContext = Blueprint->GeneratedClass->GetDefaultObject<AActor>();
	if (!ActorContext)
	{
		UE_LOG(LogTemp, Warning, TEXT("Could not add component, the given context was not an actor!"));
		return false;
	}

	USceneComponent* DefaultRootComp = nullptr;
	if (USceneComponent* RootComp = ActorContext->GetRootComponent())
	{
		DefaultRootComp = RootComp;
	}
	else
	{
		for (UActorComponent* Component : ActorContext->GetComponents())
		{
			if (USceneComponent* SceneComp = Cast<USceneComponent>(Component))
			{
				DefaultRootComp = SceneComp;
				break;
			}
		}
	}
	FName DefaultRootName = DefaultRootComp ? DefaultRootComp->GetFName() : NAME_None;

	USCS_Node* DefaultSceneRootNode = Blueprint->SimpleConstructionScript->GetDefaultSceneRootNode();
	USCS_Node* DefaultRootNode = nullptr;
	USCS_Node* ParentNode = nullptr;

	//Find Blueprint Nodes
	TArray<UBlueprintGeneratedClass*> BPStack;
	UBlueprint::GetBlueprintHierarchyFromClass(ActorContext->GetClass(), BPStack);
	TArray<const USimpleConstructionScript*> SCSStack;
	SCSStack.Reserve(BPStack.Num() + 1);
	SCSStack.Add(Blueprint->SimpleConstructionScript);

	for (UBlueprintGeneratedClass* BPGC : BPStack)
	{
		if (BPGC && BPGC->SimpleConstructionScript)
		{
			SCSStack.AddUnique(BPGC->SimpleConstructionScript);
		}
	}

	for (int32 StackIndex = SCSStack.Num() - 1; StackIndex >= 0; --StackIndex)
	{
		if (DefaultRootNode == nullptr)
		{
			const TArray<USCS_Node*>& RootNodes = SCSStack[StackIndex]->GetRootNodes();
			for (int32 RootNodeIndex = 0; RootNodeIndex < RootNodes.Num() && DefaultRootNode == nullptr; ++RootNodeIndex)
			{
				USCS_Node* RootNode = RootNodes[RootNodeIndex];
				if (RootNode != nullptr
					&& RootNode != DefaultSceneRootNode
					&& RootNode->ComponentTemplate != nullptr
					&& RootNode->ComponentTemplate->IsA<USceneComponent>())
				{
					if (DefaultRootName == NAME_None)
					{
						DefaultRootNode = RootNode;
					}
					else if (RootNode->GetVariableName() == DefaultRootName || (RootNode->ComponentTemplate && RootNode->ComponentTemplate->GetFName() == DefaultRootName))
					{
						DefaultRootNode = RootNode;
					}
				}
			}
		}
		if (ParentNode == nullptr && ParentName != NAME_None)
		{
			ParentNode = SCSStack[StackIndex]->FindSCSNode(ParentName);
		}
		if (DefaultRootNode != nullptr && (ParentNode != nullptr || ParentName == NAME_None))
		{
			break;
		}
	}
	//Find Blueprint Nodes

	ParentNode = ParentNode ? ParentNode : DefaultRootNode;

	USCS_Node* ChildNode = Blueprint->SimpleConstructionScript->CreateNode(ComponentClass, ComponentName);
	if (ParentNode != nullptr)
	{
		USimpleConstructionScript* ParentSCS = ParentNode->GetSCS();
		USimpleConstructionScript* ChildSCS = ChildNode->GetSCS();

		if (ParentSCS == ChildSCS)
		{
			// Add the child into the parent's list of children
			if (!ParentNode->GetChildNodes().Contains(ChildNode))
			{
				ParentNode->AddChildNode(ChildNode);
			}
		}
		else
		{
			// Adds the child to the SCS root set if not already present
			ChildSCS->AddNode(ChildNode);

			// Set parameters to parent this node to the "inherited" SCS node
			ChildNode->SetParent(ParentNode);
		}
	}
	else
	{
		//UE_LOG(LogTemp, Warning, TEXT("Valid parent component not found, a scene coamponent will be created as root");

		Blueprint->SimpleConstructionScript->AddNode(ChildNode);
		ChildNode->SetParent(DefaultRootComp);
	}

	//UActorComponent* ComponentTemplate = ChildNode->GetActualComponentTemplate(Cast<UBlueprintGeneratedClass>(Blueprint->GeneratedClass));
	UActorComponent* ComponentTemplate = GetOrCreateActualComponentTemplate(ChildNode, Cast<UBlueprintGeneratedClass>(Blueprint->GeneratedClass));
	if (USceneComponent* SceneComponentTemplate = Cast<USceneComponent>(ComponentTemplate))
	{
		SceneComponentTemplate->SetRelativeTransform(RelativeTransform);
		SceneComponentTemplate->UpdateComponentToWorld();
		NewComponentTemplate = SceneComponentTemplate;
	}

	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);

	return true;
}

bool UReEnvEditorLibrary::RemoveSceneComponentsFromBlueprintActor(UObject* Context, TSubclassOf<USceneComponent> ComponentClass)
{
	UBlueprint* Blueprint = Cast<UBlueprint>(Context);
	if (Blueprint == nullptr || ComponentClass == nullptr)
	{
		UE_LOG(LogTemp, Warning, TEXT("Invalid blueprint context!"));
		return false;
	}

	TArray<USCS_Node*> AllNodes = Blueprint->SimpleConstructionScript->GetAllNodes();
	if (AllNodes.Num() == 0)
		return true;

	TArray<USCS_Node*> NodesToRemove;
	for (USCS_Node* Node : AllNodes)
	{
		if (Node->ComponentClass == ComponentClass)
		{
			NodesToRemove.Add(Node);
		}
	}

	for (USCS_Node* Node : NodesToRemove)
	{
		Blueprint->SimpleConstructionScript->RemoveNodeAndPromoteChildren(Node);
	}

	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);

	return true;
}

bool UReEnvEditorLibrary::SetStaticMeshToBlueprintActor(UObject* Context, UStaticMesh* StaticMesh, FName ComponentTag)
{
	UBlueprint* Blueprint = Cast<UBlueprint>(Context);
	if (Blueprint == nullptr || StaticMesh == nullptr)
	{
		UE_LOG(LogTemp, Warning, TEXT("Invalid blueprint context!"));
		return false;
	}

	const AActor* ActorContext = Blueprint->GeneratedClass->GetDefaultObject<AActor>();
	if (!ActorContext)
	{
		UE_LOG(LogTemp, Warning, TEXT("Could not add component, the given context was not an actor!"));
		return false;
	}

	const bool bFilterTag = ComponentTag != NAME_None;
	UBlueprintGeneratedClass* BlueprintGeneratedClass = CastChecked<UBlueprintGeneratedClass>(Blueprint->GeneratedClass);
	bool Done = false;

	//Blueprint->SimpleConstructionScript->ValidateSceneRootNodes();

	//Check Native Components
	{
		TArray<UObject*> SubObjects;
		Blueprint->GeneratedClass->GetDefaultObjectSubobjects(SubObjects);
		for (UObject* SubObject : SubObjects)
		{
			if (UStaticMeshComponent* StaticMeshComponent = Cast<UStaticMeshComponent>(SubObject))
			{
				bool bIsValidComp = bFilterTag ? StaticMeshComponent->ComponentHasTag(ComponentTag) : true;
				if (bIsValidComp)
				{
					StaticMeshComponent->SetStaticMesh(StaticMesh);
					Done = true;
					break;
				}
			}
		}
	}

	//Check SCS Components
	if (!Done)
	{
		//Force create InheritableComponentHandler
		Blueprint->GetInheritableComponentHandler(true);

		TArray<UBlueprintGeneratedClass*> BPStack;
		UBlueprint::GetBlueprintHierarchyFromClass(ActorContext->GetClass(), BPStack);
		TArray<const USimpleConstructionScript*> SCSStack;
		SCSStack.Reserve(BPStack.Num() + 1);
		SCSStack.Add(Blueprint->SimpleConstructionScript);

		for (UBlueprintGeneratedClass* BPGC : BPStack)
		{
			if (BPGC && BPGC->SimpleConstructionScript)
			{
				SCSStack.AddUnique(BPGC->SimpleConstructionScript);
			}
		}

		for (int32 StackIndex = SCSStack.Num() - 1; StackIndex >= 0; --StackIndex)
		{
			TArray<USCS_Node*> AllNodes = SCSStack[StackIndex]->GetAllNodes();
			for (USCS_Node* Node : AllNodes)
			{
				if (Node->ComponentClass->IsChildOf<UStaticMeshComponent>())
				{
					UActorComponent* ActualComponent = GetOrCreateActualComponentTemplate(Node, BlueprintGeneratedClass);
					bool bIsValidComp = bFilterTag ? ActualComponent->ComponentHasTag(ComponentTag) : true;
					if (bIsValidComp)
					{
						UStaticMeshComponent* StaticMeshComponent = Cast<UStaticMeshComponent>(ActualComponent);
						StaticMeshComponent->SetStaticMesh(StaticMesh);
						Done = true;
						break;
					}
				}
			}
		}
	}

	if (Done)
		FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);

	return Done;
}

USceneComponent* UReEnvEditorLibrary::FindComponentTemplateOnBlueprintActor(UObject* Context,
                                                                            TSubclassOf<USceneComponent> ComponentClass, FName ComponentTag)
{
	UBlueprint* Blueprint = Cast<UBlueprint>(Context);
	if (Blueprint == nullptr)
	{
		UE_LOG(LogTemp, Warning, TEXT("Invalid blueprint context!"));
		return nullptr;
	}
	if (ComponentClass == nullptr)
		return nullptr;

	const AActor* ActorContext = Blueprint->GeneratedClass->GetDefaultObject<AActor>();
	if (!ActorContext)
	{
		UE_LOG(LogTemp, Warning, TEXT("Could not add component, the given context was not an actor!"));
		return nullptr;
	}
	const bool bFilterTag = ComponentTag != NAME_None;
	USceneComponent* ComponentTemplate = nullptr;
	UBlueprintGeneratedClass* BlueprintGeneratedClass = CastChecked<UBlueprintGeneratedClass>(Blueprint->GeneratedClass);

	//Check Native Components
	{
		TArray<UObject*> SubObjects;
		Blueprint->GeneratedClass->GetDefaultObjectSubobjects(SubObjects);
		for (UObject* SubObject : SubObjects)
		{
			if (SubObject->GetClass() == ComponentClass)
			{
				USceneComponent* SceneComponent = Cast<USceneComponent>(SubObject);
				bool bIsValidComp = bFilterTag ? SceneComponent->ComponentHasTag(ComponentTag) : true;
				if (bIsValidComp)
				{
					ComponentTemplate = SceneComponent;
					break;
				}
			}
		}
	}

	//Check SCS Components
	if (ComponentTemplate == nullptr)
	{
		//Force create InheritableComponentHandler
		Blueprint->GetInheritableComponentHandler(true);

		TArray<UBlueprintGeneratedClass*> BPStack;
		UBlueprint::GetBlueprintHierarchyFromClass(ActorContext->GetClass(), BPStack);
		TArray<const USimpleConstructionScript*> SCSStack;
		SCSStack.Reserve(BPStack.Num() + 1);
		SCSStack.Add(Blueprint->SimpleConstructionScript);

		for (UBlueprintGeneratedClass* BPGC : BPStack)
		{
			if (BPGC && BPGC->SimpleConstructionScript)
			{
				SCSStack.AddUnique(BPGC->SimpleConstructionScript);
			}
		}

		for (int32 StackIndex = SCSStack.Num() - 1; StackIndex >= 0; --StackIndex)
		{
			TArray<USCS_Node*> AllNodes = SCSStack[StackIndex]->GetAllNodes();
			for (USCS_Node* Node : AllNodes)
			{
				if (Node->ComponentClass == ComponentClass)
				{
					UActorComponent* ActualComponent = GetOrCreateActualComponentTemplate(Node, BlueprintGeneratedClass);
					bool bIsValidComp = bFilterTag ? ActualComponent->ComponentHasTag(ComponentTag) : true;
					if (bIsValidComp)
					{
						ComponentTemplate = Cast<USceneComponent>(ActualComponent);
						break;
					}
				}
			}
		}
	}

	return ComponentTemplate;
}

AActor* UReEnvEditorLibrary::GetBlueprintDefaultActor(UObject* Context)
{
	UBlueprint* Blueprint = Cast<UBlueprint>(Context);
	if (Blueprint == nullptr)
	{
		UE_LOG(LogTemp, Warning, TEXT("Invalid blueprint context!"));
		return nullptr;
	}

	AActor* ActorContext = Blueprint->GeneratedClass->GetDefaultObject<AActor>();
	return ActorContext;
}

void UReEnvEditorLibrary::CompileAndSaveBlueprint(UObject* Context)
{
	UBlueprint* Blueprint = Cast<UBlueprint>(Context);
	if (Blueprint == nullptr)
	{
		UE_LOG(LogTemp, Warning, TEXT("Invalid blueprint context!"));
		return;
	}

	FCompilerResultsLog Results;
	FBPCompileRequest Request(Blueprint, EBlueprintCompileOptions::SkipSave, &Results);
	FBlueprintCompilationManager::CompileSynchronously(Request);

	//Save Package
	TArray<UPackage*> PackagesToSave;
	PackagesToSave.Add(Blueprint->GetPackage());
	UEditorLoadingAndSavingUtils::SavePackages(PackagesToSave, true);
}
#else
bool UReEnvEditorLibrary::AddSceneComponentToBlueprintActor(
	USceneComponent*& NewComponentTemplate, UObject* Context, TSubclassOf<USceneComponent> ComponentClass,
	const FTransform& RelativeTransform, FName ComponentName, FName ParentName)
{
	NewComponentTemplate = nullptr;
	return false;
}

bool UReEnvEditorLibrary::RemoveSceneComponentsFromBlueprintActor(UObject* Context, TSubclassOf<USceneComponent> ComponentClass)
{
	return false;
}

bool UReEnvEditorLibrary::SetStaticMeshToBlueprintActor(UObject* Context, UStaticMesh* StaticMesh, FName ComponentTag)
{
	return false;
}

USceneComponent* UReEnvEditorLibrary::FindComponentTemplateOnBlueprintActor(
	UObject* Context, TSubclassOf<USceneComponent> ComponentClass, FName ComponentTag)
{
	return nullptr;
}

AActor* UReEnvEditorLibrary::GetBlueprintDefaultActor(UObject* Context)
{
	return nullptr;
}

void UReEnvEditorLibrary::CompileAndSaveBlueprint(UObject* Context)
{
}
#endif

bool UReEnvEditorLibrary::ComputeRenderTargetChannelMinMax(UTextureRenderTarget2D* InRT, FLinearColor& OutMin, FLinearColor& OutMax)
{
	OutMin = FLinearColor(0.0f, 0.0f, 0.0f, 0.0f);
	OutMax = FLinearColor(0.0f, 0.0f, 0.0f, 0.0f);

	if (InRT == nullptr) return false;

	FRenderTarget* RenderTarget = InRT->GameThread_GetRenderTargetResource();
	if (RenderTarget == nullptr) return false;

	TArray<FLinearColor> Pixels;
	if (!RenderTarget->ReadLinearColorPixels(Pixels)) return false;
	if (Pixels.IsEmpty()) return false;

	OutMin = Pixels[0];
	OutMax = Pixels[0];

	for (int32 i = 1; i < Pixels.Num(); i++)
	{
		OutMin.R = FMath::Min(OutMin.R, Pixels[i].R);
		OutMin.G = FMath::Min(OutMin.G, Pixels[i].G);
		OutMin.B = FMath::Min(OutMin.B, Pixels[i].B);
		OutMin.A = FMath::Min(OutMin.A, Pixels[i].A);

		OutMax.R = FMath::Max(OutMax.R, Pixels[i].R);
		OutMax.G = FMath::Max(OutMax.G, Pixels[i].G);
		OutMax.B = FMath::Max(OutMax.B, Pixels[i].B);
		OutMax.A = FMath::Max(OutMax.A, Pixels[i].A);
	}

	return true;
}

float UReEnvEditorLibrary::GetDefaultCustomPrimitiveDataFloat(UPrimitiveComponent* PrimitiveComponent, int32 DataIndex)
{
	if (IsValid(PrimitiveComponent))
	{
		const FCustomPrimitiveData& CPD = PrimitiveComponent->GetDefaultCustomPrimitiveData();
		if (CPD.Data.IsValidIndex(DataIndex))
		{
			return CPD.Data[DataIndex];
		}
	}
	return 0.0f;
}

FVector4 UReEnvEditorLibrary::GetDefaultCustomPrimitiveDataVector4(UPrimitiveComponent* PrimitiveComponent, int32 DataIndex)
{
	if (IsValid(PrimitiveComponent))
	{
		const FCustomPrimitiveData& CPD = PrimitiveComponent->GetDefaultCustomPrimitiveData();
		if (DataIndex >= 0 && CPD.Data.IsValidIndex(DataIndex + 3))
		{
			return FVector4(CPD.Data[DataIndex], CPD.Data[DataIndex + 1], CPD.Data[DataIndex + 2], CPD.Data[DataIndex + 3]);
		}
	}
	return FVector4();
}

#if WITH_EDITOR
bool UReEnvEditorLibrary::GetMeshBuildSettings(UStaticMesh* StaticMesh, int32 LODIndex, FMeshBuildSettings& BuildSettings)
{
	if (!IsValid(StaticMesh)) return false;
	if (LODIndex >= StaticMesh->GetNumLODs()) return false;

	FStaticMeshSourceModel& SrcModel = StaticMesh->GetSourceModel(LODIndex);
	BuildSettings = SrcModel.BuildSettings;

	return true;
}

bool UReEnvEditorLibrary::UpdateMeshBuildSettings(UStaticMesh* StaticMesh, int32 LODIndex, const FMeshBuildSettings& BuildSettings)
{
	if (!IsValid(StaticMesh)) return false;
	if (LODIndex >= StaticMesh->GetNumLODs()) return false;

	FlushRenderingCommands();

	StaticMesh->Modify();

	FStaticMeshSourceModel& SrcModel = StaticMesh->GetSourceModel(LODIndex);
	SrcModel.BuildSettings = BuildSettings;

	StaticMesh->PostEditChange();

	return true;
}

bool UReEnvEditorLibrary::GetMeshNaniteSettings(UStaticMesh* StaticMesh, FMeshNaniteSettings& NaniteSettings)
{
	if (!IsValid(StaticMesh)) return false;

	NaniteSettings = StaticMesh->GetNaniteSettings();

	return true;
}

bool UReEnvEditorLibrary::UpdateMeshNaniteSettings(UStaticMesh* StaticMesh, const FMeshNaniteSettings& NaniteSettings)
{
	if (!IsValid(StaticMesh)) return false;

	FlushRenderingCommands();

	StaticMesh->Modify();

	StaticMesh->SetNaniteSettings(NaniteSettings);

	StaticMesh->PostEditChange();

	return true;
}

bool UReEnvEditorLibrary::UpdateMeshSettings(UStaticMesh* StaticMesh, const FMeshNaniteSettings& NaniteSettings, const TArray<FMeshBuildSettings>& BuildSettings, bool bGenerateMeshDistanceField)
{
	if (!IsValid(StaticMesh)) return false;

	FlushRenderingCommands();

	StaticMesh->Modify();

	StaticMesh->SetNaniteSettings(NaniteSettings);

	for (int32 i = 0; i < BuildSettings.Num(); i++)
	{
		if (i >= StaticMesh->GetNumLODs())
			break;
		FStaticMeshSourceModel& SrcModel = StaticMesh->GetSourceModel(i);
		SrcModel.BuildSettings = BuildSettings[i];
	}

	StaticMesh->bGenerateMeshDistanceField = bGenerateMeshDistanceField;

	StaticMesh->PostEditChange();

	return true;
}
#else
bool UReEnvEditorLibrary::GetMeshBuildSettings(UStaticMesh* StaticMesh, int32 LODIndex, FMeshBuildSettings& BuildSettings)
{
	return false;
}

bool UReEnvEditorLibrary::UpdateMeshBuildSettings(UStaticMesh* StaticMesh, int32 LODIndex, const FMeshBuildSettings& BuildSettings)
{
	return false;
}

bool UReEnvEditorLibrary::GetMeshNaniteSettings(UStaticMesh* StaticMesh, FMeshNaniteSettings& NaniteSettings)
{
	return false;
}

bool UReEnvEditorLibrary::UpdateMeshNaniteSettings(UStaticMesh* StaticMesh, const FMeshNaniteSettings& NaniteSettings)
{
	return false;
}

bool UReEnvEditorLibrary::UpdateMeshSettings(UStaticMesh* StaticMesh, const FMeshNaniteSettings& NaniteSettings,
	const TArray<FMeshBuildSettings>& BuildSettings, bool bGenerateMeshDistanceField)
{
	return false;
}
#endif
