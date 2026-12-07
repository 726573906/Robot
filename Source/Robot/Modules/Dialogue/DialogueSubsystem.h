#pragma once

#include "CoreMinimal.h"
#include "RobotDialogueTypes.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "DialogueSubsystem.generated.h"

class ARobotPlayerState;
class UDialogueActionExecutor;
class UDialogueAsset;
class UDialogueConditionEvaluator;
class UDialogueSaveGame;

using FDialogueRequestCallback = TFunction<void(EDialogueRequestResult Result,
	const FDialogueNodeView& Node, const TArray<FDialogueEndEvent>& EndEvents)>;

USTRUCT()
struct FDialogueRuntimeSession
{
	GENERATED_BODY()

	UPROPERTY()
	FName DialogueId;

	UPROPERTY()
	FName CurrentNodeId;

	UPROPERTY()
	int64 RunSequence = 0;

	UPROPERTY()
	bool bBusy = false;
};

/** 服务器权威的对话流程、个人存档与道具动作协调器。 */
UCLASS()
class ROBOT_API UDialogueSubsystem : public USaveGameSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	void Server_StartByGroup(ARobotPlayerState* PlayerState, FName GroupId,
		const FDialogueRequestCallback& Callback);
	void Server_StartDialogue(ARobotPlayerState* PlayerState, FName DialogueId,
		const FDialogueRequestCallback& Callback);
	void Server_Advance(ARobotPlayerState* PlayerState,
		const FDialogueRequestCallback& Callback);
	void Server_SelectOption(ARobotPlayerState* PlayerState, FName OptionId,
		const FDialogueRequestCallback& Callback);
	void Server_End(ARobotPlayerState* PlayerState,
		const FDialogueRequestCallback& Callback);

	/** 服务器查询分组下当前满足条件的对话 ID，按优先级降序。 */
	void Server_GetAvailableDialogueIds(ARobotPlayerState* PlayerState, FName GroupId,
		TArray<FName>& OutDialogueIds) const;

protected:
	virtual FString GetSlotName() const override;
	virtual TSubclassOf<UBaseSaveGame> GetSaveGameClass() override;

private:
	void BuildRegistry();
	/** 确保个人对话存档已加载；新玩家没有文件时创建空存档。 */
	void EnsureSaveGame(ARobotPlayerState* PlayerState,
		const TFunction<void(UDialogueSaveGame*)>& Callback);
	const UDialogueAsset* FindDialogue(FName DialogueId) const;
	const UDialogueAsset* SelectDialogueForGroup(ARobotPlayerState* PlayerState, FName GroupId) const;
	bool CanStartDialogue(ARobotPlayerState* PlayerState, const UDialogueAsset* Asset) const;
	FDialogueNodeView BuildNodeView(ARobotPlayerState* PlayerState, const UDialogueAsset* Asset,
		const FDialogueNodeDefinition& Node) const;
	void TransitionToNode(ARobotPlayerState* PlayerState, const UDialogueAsset* Asset,
		FName TargetNodeId, const TArray<FResolvedDialogueAction>& SourceActions,
		const FDialogueRequestCallback& Callback);
	static void AppendResolvedActions(FName DialogueId, int64 RunSequence, const FString& Source,
		const TArray<FDialogueItemAction>& Actions, TArray<FResolvedDialogueAction>& OutActions);
	static void FinishRequest(const FDialogueRequestCallback& Callback,
		EDialogueRequestResult Result, const FDialogueNodeView& Node = FDialogueNodeView(),
		const TArray<FDialogueEndEvent>& EndEvents = TArray<FDialogueEndEvent>());
	void BindServer(FSubsystemCollectionBase& Collection);

	UFUNCTION()
	void OnServerStartGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION()
	void OnServerQuitGame(const FUniqueNetIdRepl& UserId);

	UPROPERTY(Transient)
	TMap<FName, TObjectPtr<UDialogueAsset>> DialogueRegistry;

	UPROPERTY(Transient)
	TMap<FString, FDialogueRuntimeSession> ActiveSessions;

	UPROPERTY(Transient)
	TObjectPtr<UDialogueConditionEvaluator> ConditionEvaluator;

	UPROPERTY(Transient)
	TObjectPtr<UDialogueActionExecutor> ActionExecutor;
};

