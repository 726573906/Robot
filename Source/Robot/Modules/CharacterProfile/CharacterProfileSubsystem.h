#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "Robot/Modules/CharacterProfile/Data/CharacterProfile.h"
#include "CharacterProfileSubsystem.generated.h"

UENUM(BlueprintType)
enum class ERobotCharacterProfileState : uint8
{
	/** 尚未发起本地角色档案读取。 */
	Unloaded,
	/** 本地角色档案正在异步读取。 */
	Loading,
	/** 读取完成；此状态下档案可能有角色，也可能允许首次创建。 */
	Ready,
	/** 身份无效、存档损坏或读取流程失败。 */
	Failed
};

/** 本地角色档案读取完成后通知界面的事件。 */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FOnRobotCharacterProfileLoaded,
	bool, bSucceeded,
	bool, bHasCharacter,
	const FRobotCharacterProfile&, Profile);

/** 本地唯一角色创建及持久化完成后通知界面的事件。 */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FOnRobotCharacterCreated,
	bool, bSucceeded,
	const FRobotCharacterProfile&, Profile,
	const FText&, Message);

/** 世界服务器解析角色档案后的内部异步回调。 */
using FRobotCharacterResolveCallback = TFunction<void(bool bSucceeded,
	const FRobotCharacterProfile& Profile, bool bCreated)>;

/**
 * 账号角色档案独立模块。
 * 客户端在创建或加入世界前加载/创建；世界服务器按同一账号独立读取并禁止重复创建。
 */
UCLASS()
class ROBOT_API UCharacterProfileSubsystem : public USaveGameSubsystem
{
	GENERATED_BODY()

public:
	/** 初始化角色档案模块并注册服务器存档生命周期参与者。 */
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	/** 解绑服务器事件，避免 GameInstance 销毁后收到回调。 */
	virtual void Deinitialize() override;

	/** 读取本地账号角色档案；重复调用会合并到同一次读取。 */
	UFUNCTION(BlueprintCallable, Category="Character Profile")
	void Req_LoadCharacterProfile();

	/** 创建当前账号的唯一角色；只有档案已加载且尚无角色时才会受理。 */
	UFUNCTION(BlueprintCallable, Category="Character Profile")
	bool Req_CreateCharacter(const FText& CharacterName);

	/** 返回客户端角色档案加载状态。 */
	UFUNCTION(BlueprintPure, Category="Character Profile")
	ERobotCharacterProfileState GetLocalProfileState() const { return LocalProfileState; }

	/** 当前本地账号是否已有不可重复创建的角色。 */
	UFUNCTION(BlueprintPure, Category="Character Profile")
	bool HasLocalCharacter() const { return LocalProfileState == ERobotCharacterProfileState::Ready
		&& LocalProfile.IsCreated(); }

	/** 返回已加载的本地角色档案；无角色时返回空档案。 */
	UFUNCTION(BlueprintPure, Category="Character Profile")
	FRobotCharacterProfile GetLocalCharacterProfile() const { return LocalProfile; }

	/** 本地账号退出时清空客户端档案状态，防止后续账号复用前一个角色。 */
	void ResetLocalProfileState();

	/** 角色档案读取完成事件。 */
	UPROPERTY(BlueprintAssignable, Category="Character Profile")
	FOnRobotCharacterProfileLoaded OnCharacterProfileLoaded;

	/** 一次性角色创建完成事件。 */
	UPROPERTY(BlueprintAssignable, Category="Character Profile")
	FOnRobotCharacterCreated OnCharacterCreated;

	/** 服务器返回指定账号已经读取且通过所有者校验的角色档案。 */
	bool Server_GetCharacterProfile(const FUniqueNetIdRepl& UserId,
		FRobotCharacterProfile& OutProfile) const;
	/** 服务器查询指定账号是否已经拥有有效角色。 */
	bool Server_HasCharacter(const FUniqueNetIdRepl& UserId) const;
	/** 服务器读取已有角色，或使用入服名称首次创建角色并保存。 */
	void Server_ResolveCharacterForWorld(const FUniqueNetIdRepl& UserId,
		const FText& ProposedName, const FRobotCharacterResolveCallback& Callback);
	/** 在登录阶段暂存客户端提交的角色名称，等待存档生命周期读取后处理。 */
	void Server_StageIncomingCharacter(const FUniqueNetIdRepl& UserId, const FText& CharacterName);
	/** 将已确认的角色名写入 PlayerState，并通知 GameMode 创建 Pawn。 */
	void Server_ActivateCharacter(const FUniqueNetIdRepl& UserId);

protected:
	/** 返回角色档案专用存档槽。 */
	virtual FString GetSlotName() const override;
	/** 返回角色档案存档对象类型。 */
	virtual TSubclassOf<UBaseSaveGame> GetSaveGameClass() override;

private:
	/** 去除首尾空白并校验角色名长度和控制字符。 */
	static bool NormalizeAndValidateName(const FText& InName, FString& OutName);
	/** 注册角色档案在玩家加载、保存和 Ready 阶段的处理函数。 */
	void BindServer(FSubsystemCollectionBase& Collection);
	/** 处理本地角色档案异步读取结果。 */
	void FinishLocalLoad(bool bSucceeded, bool bSaveNotFound, UBaseSaveGame* SaveGame);
	/** 查找账号对应的控制器，恢复显示名并创建角色 Pawn。 */
	bool ActivateCharacterOnController(const FUniqueNetIdRepl& UserId,
		const FRobotCharacterProfile& Profile);

	/** 服务器玩家存档加载开始时读取或首次创建角色档案。 */
	UFUNCTION()
	void OnServerStartGame(const FUniqueNetIdRepl& UserId);
	/** 玩家退出时保存角色档案并完成存档屏障。 */
	UFUNCTION()
	void OnServerQuitGame(const FUniqueNetIdRepl& UserId);
	/** 所有玩家存档读取完成后再次确认角色 Pawn 已激活。 */
	UFUNCTION()
	void OnServerPlayerReady(const FUniqueNetIdRepl& UserId, bool bLoadSucceeded);
	UFUNCTION()
	void HandleLocalProfilePrompt(bool bSucceeded, bool bHasCharacter, const FRobotCharacterProfile& Profile);
	UFUNCTION()
	void HandleCharacterCreatedPrompt(bool bSucceeded, const FRobotCharacterProfile& Profile, const FText& Message);

	/** 当前本地角色档案读取状态。 */
	ERobotCharacterProfileState LocalProfileState = ERobotCharacterProfileState::Unloaded;
	/** 当前本地账号已读取的角色档案。 */
	FRobotCharacterProfile LocalProfile;
	/** 防止角色创建按钮重复提交并发保存。 */
	bool bLocalCreateInProgress = false;
	/** 账号切换时递增，用于丢弃旧账号迟到的异步回调。 */
	uint64 LocalProfileRequestGeneration = 0;
	/** 按稳定账号键暂存尚未进入存档解析阶段的入服角色名。 */
	TMap<FString, FText> StagedIncomingCharacterNames;
};
