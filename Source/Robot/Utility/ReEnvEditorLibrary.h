
#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "ReEnvEditorLibrary.generated.h"

class UTextureRenderTarget2D;
class USceneComponent;
class UPrimitiveComponent;

/**
 * 
 */
UCLASS()
class ROBOT_API UReEnvEditorLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
public:
	/** 执行 AddSceneComponentToBlueprintActor。 */
	UFUNCTION(BlueprintCallable, Category = "ReEnvEditor")
	static bool AddSceneComponentToBlueprintActor(USceneComponent*& NewComponentTemplate,
		UObject* Context, TSubclassOf<USceneComponent> ComponentClass, const FTransform& RelativeTransform,
		FName ComponentName = NAME_None, FName ParentName = NAME_None);

	/** 执行 RemoveSceneComponentsFromBlueprintActor。 */
	UFUNCTION(BlueprintCallable, Category = "ReEnvEditor")
	static bool RemoveSceneComponentsFromBlueprintActor(UObject* Context, TSubclassOf<USceneComponent> ComponentClass);
	
	/** 设置 SetStaticMeshToBlueprintActor。 */
	UFUNCTION(BlueprintCallable, Category = "ReEnvEditor")
	static bool SetStaticMeshToBlueprintActor(UObject* Context, UStaticMesh* StaticMesh, FName ComponentTag = NAME_None);

	/** 查询或计算 FindComponentTemplateOnBlueprintActor。 */
	UFUNCTION(BlueprintCallable, Category = "ReEnvEditor")
	static USceneComponent* FindComponentTemplateOnBlueprintActor(UObject* Context, TSubclassOf<USceneComponent> ComponentClass, FName ComponentTag = NAME_None);

	/** 查询或计算 GetBlueprintDefaultActor。 */
	UFUNCTION(BlueprintCallable, Category = "ReEnvEditor")
	static AActor* GetBlueprintDefaultActor(UObject* Context);

	/** 执行 CompileAndSaveBlueprint。 */
	UFUNCTION(BlueprintCallable, Category = "ReEnvEditor")
	static void CompileAndSaveBlueprint(UObject* Context);

	/** 执行 ComputeRenderTargetChannelMinMax。 */
	UFUNCTION(BlueprintCallable, Category = "ReEnvEditor")
	static bool ComputeRenderTargetChannelMinMax(UTextureRenderTarget2D* InRT, FLinearColor& OutMin, FLinearColor& OutMax);

	/** 查询或计算 GetDefaultCustomPrimitiveDataFloat。 */
	UFUNCTION(BlueprintPure, Category = "ReEnvEditor|Primitive")
	static float GetDefaultCustomPrimitiveDataFloat(UPrimitiveComponent* PrimitiveComponent, int32 DataIndex);

	/** 查询或计算 GetDefaultCustomPrimitiveDataVector4。 */
	UFUNCTION(BlueprintPure, Category = "ReEnvEditor|Primitive")
	static FVector4 GetDefaultCustomPrimitiveDataVector4(UPrimitiveComponent* PrimitiveComponent, int32 DataIndex);

	/** 查询或计算 GetMeshBuildSettings。 */
	UFUNCTION(BlueprintPure, Category = "ReEnvEditor|StaticMesh")
	static bool GetMeshBuildSettings(UStaticMesh* StaticMesh, int32 LODIndex, FMeshBuildSettings& BuildSettings);

	/** 执行 UpdateMeshBuildSettings。 */
	UFUNCTION(BlueprintCallable, Category = "ReEnvEditor|StaticMesh")
	static bool UpdateMeshBuildSettings(UStaticMesh* StaticMesh, int32 LODIndex, const FMeshBuildSettings& BuildSettings);

	/** 查询或计算 GetMeshNaniteSettings。 */
	UFUNCTION(BlueprintPure, Category = "ReEnvEditor|StaticMesh")
	static bool GetMeshNaniteSettings(UStaticMesh* StaticMesh, FMeshNaniteSettings& NaniteSettings);

	/** 执行 UpdateMeshNaniteSettings。 */
	UFUNCTION(BlueprintCallable, Category = "ReEnvEditor|StaticMesh")
	static bool UpdateMeshNaniteSettings(UStaticMesh* StaticMesh, const FMeshNaniteSettings& NaniteSettings);

	/** 执行 UpdateMeshSettings。 */
	UFUNCTION(BlueprintCallable, Category = "ReEnvEditor|StaticMesh")
	static bool UpdateMeshSettings(UStaticMesh* StaticMesh, const FMeshNaniteSettings& NaniteSettings, const TArray<FMeshBuildSettings>& BuildSettings, bool bGenerateMeshDistanceField);

};
