#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "Robot/Modules/Pet/Cfgs/PetConfig.h"
#include "PetSubsystem.generated.h"

class APetActor;
class ARobotPlayerState;
class UPetConfigDataAsset;

/** 独立宠物生命周期、跟随、事件冷却和玩家存档模块。 */
UCLASS()
class ROBOT_API UPetSubsystem : public USaveGameSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	/** 机械核心运行态变化时调用；只维护已由玩家主动召唤且核心仍完好的宠物。 */
	void RefreshPlayerPets(const FUniqueNetIdRepl& UserId);
	/** 兼容旧调用名称。 */
	void RefreshPlayerPet(const FUniqueNetIdRepl& UserId) { RefreshPlayerPets(UserId); }
	/** 当前核心是否具备一次有效召唤条件；已有宠物时返回 false，且不产生消耗。 */
	bool CanSummonPet(const FUniqueNetIdRepl& UserId, int32 CoreSlotIndex) const;
	/** 由宠物核心固定能力在服务器调用；召唤状态仅保留在当前会话。 */
	bool Server_SummonPet(const FUniqueNetIdRepl& UserId, int32 CoreSlotIndex);
	/** 玩家进入死亡态时立即清理宠物和召唤状态；复活后必须再次手动召唤。 */
	void HandlePlayerDeath(const FUniqueNetIdRepl& UserId);
	/** 宠物事件盒子调用的服务器入口。 */
	bool Server_TriggerPetEvent(APetActor* Pet, FName EventId);
	/** 返回该玩家当前全部宠物；数组顺序按核心槽位升序。 */
	void GetPlayerPets(const FUniqueNetIdRepl& UserId, TArray<APetActor*>& OutPets) const;
	/** 兼容单宠物调用，返回该玩家按核心槽位排序的首个宠物。 */
	APetActor* GetPlayerPet(const FUniqueNetIdRepl& UserId) const;
	bool IsPetConfigured(const FString& PetId) const;

protected:
	virtual FString GetSlotName() const override;
	virtual TSubclassOf<UBaseSaveGame> GetSaveGameClass() override;

private:
	static const FName SaveParticipantName;
	void BindServer(FSubsystemCollectionBase& Collection);
	UPetConfigDataAsset* GetConfigDataAsset() const;
	bool ResolvePetConfig(const FString& PetId, FPetConfig& OutConfig) const;
	bool ResolveEventConfig(FName EventId, FPetEventConfig& OutConfig) const;
	bool SpawnPet(const FUniqueNetIdRepl& UserId, int32 CoreSlotIndex, const FString& PetId);
	void DestroyPlayerPet(const FUniqueNetIdRepl& UserId);
	void ClearPlayerSummons(const FUniqueNetIdRepl& UserId);
	FString MakePetKey(const FUniqueNetIdRepl& UserId, int32 CoreSlotIndex) const;
	ARobotPlayerState* FindPlayerState(const FUniqueNetIdRepl& UserId) const;
	void RefreshReadyPlayerPets();
	UFUNCTION()
	void OnDataAssetsLoaded();
	UFUNCTION()
	void OnServerStartGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION()
	void OnServerQuitGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION()
	void OnServerPlayerReady(const FUniqueNetIdRepl& UserId, bool bLoadSucceeded);

	UPROPERTY(Transient)
	TMap<FString, TObjectPtr<APetActor>> ActivePets;
	/** 成功按键召唤的 user|slot 集合；不存档，死亡/离线/损坏/卸下都会清除。 */
	TSet<FString> SummonedPetKeys;
	FTimerHandle RefreshPetsTimer;
};
