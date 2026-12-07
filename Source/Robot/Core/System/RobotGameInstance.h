
#pragma once

#include "CoreMinimal.h"
#include "Engine/GameInstance.h"
#include "RobotGameInstance.generated.h"

class UCommonSession_SearchResult;
struct FOnlineResultInformation;

/**
 * 项目自己的 GameInstance，不依赖 CommonGame。
 * CommonUser 会话所需的初始化、邀请加入和退出清理由项目自行维护。
 */
UCLASS(Config = Game)
class ROBOT_API URobotGameInstance : public UGameInstance
{
	GENERATED_BODY()

public:
	/** 初始化 CommonUser 平台特征与外部会话邀请监听。 */
	virtual void Init() override;
	/** 解绑邀请监听并释放暂存的搜索结果。 */
	virtual void Shutdown() override;
	/** 清理账号、会话、角色档案和世界上下文后返回主菜单。 */
	virtual void ReturnToMainMenu() override;

private:
	/** 统一清理本地账号和世界会话状态，避免跨账号或跨世界复用。 */
	void ResetUserAndSessionState();
	/** 将平台邀请转换为经过世界绑定校验的加入请求。 */
	void HandleUserRequestedSession(const FPlatformUserId& PlatformUserId,
		UCommonSession_SearchResult* RequestedSession,
		const FOnlineResultInformation& RequestedSessionResult);

	/** CommonSession 外部邀请事件的原生委托句柄。 */
	FDelegateHandle UserRequestedSessionHandle;

	/** 回调执行期间用于保持平台邀请搜索结果有效。 */
	UPROPERTY(Transient)
	TObjectPtr<UCommonSession_SearchResult> PendingRequestedSession;
};
