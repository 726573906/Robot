
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "Robot/Core/Map/Cfgs/MapConfig.h"
#include "Robot/Modules/World/Data/RobotWorldKickResult.h"
#include "RobotGameMode.generated.h"

class ARobotPlayerController;
class UConfigRegistryDataAsset;
class UBaseGameLayer;
class UBaseModuleInit;

UCLASS(Config = Game)
class ARobotGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	/** 配置项目使用的 GameState、GameSession、Controller、PlayerState 和 Pawn 类型。 */
	ARobotGameMode(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());
	/** 解析世界旅行参数并恢复当前世界上下文。 */
	virtual void InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage) override;
	/** 保留 GameMode 组件预初始化扩展点。 */
	virtual void PreInitializeComponents() override;
	/** 保留 GameState 初始化扩展点。 */
	virtual void InitGameState() override;
	/** 在创建控制器前校验平台身份和重复登录状态。 */
	virtual void PreLogin(const FString& Options, const FString& Address, const FUniqueNetIdRepl& UniqueId, FString& ErrorMessage) override;
	/** 校验会话绑定世界 ID 和角色名，并暂存到角色档案模块。 */
	virtual FString InitNewPlayer(APlayerController* NewPlayerController, const FUniqueNetIdRepl& UniqueId, const FString& Options, const FString& Portal = TEXT("")) override;
	/** 有效世界中为玩家启动全部存档参与者的加载生命周期。 */
	virtual void PostLogin(APlayerController* PlayerController) override;
	/** 禁止引擎在角色档案确认前自动创建 Pawn。 */
	virtual void HandleStartingNewPlayer_Implementation(APlayerController* NewPlayer) override;
	/** 玩家断开时启动服务器退出存档生命周期。 */
	virtual void Logout(AController* Exiting) override;
	/** 无缝旅行后为已存在的控制器补启动存档生命周期。 */
	virtual void StartPlay() override;

	/** 将按稳定账号键查找和踢人的请求转发给权威 GameSession。 */
	ERobotWorldKickResult KickPlayerByPlayerAccountId(APlayerController* RequestingPlayer, const FString& TargetPlayerAccountId, const FText& KickReason);
	/** 查询指定请求控制器是否是当前世界创建者并具备踢人权限。 */
	bool CanKickPlayers(const APlayerController* RequestingPlayer) const;
	/** 角色档案确认后显式为控制器创建 Pawn。 */
	void Server_ActivatePlayerCharacter(APlayerController* PlayerController);

private:
	/** 监听主机旅行期间暂存的角色名，用于无缝旅行后恢复角色。 */
	FText HostTravelCharacterName;
};
