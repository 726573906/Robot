// Fill out your copyright notice in the Description page of Project Settings.


#include "RobotGameInstance.h"

#include "CommonSessionSubsystem.h"
#include "CommonUISettings.h"
#include "CommonUserSubsystem.h"
#include "ICommonUIModule.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/PlayerController.h"
#include "Robot/Modules/CharacterProfile/CharacterProfileSubsystem.h"
#include "Robot/Modules/World/WorldSessionSubsystem.h"
#include "Robot/Modules/World/WorldContextSubsystem.h"

void URobotGameInstance::Init()
{
	Super::Init();

	if (UCommonUserSubsystem* UserSubsystem = GetSubsystem<UCommonUserSubsystem>())
	{
		UserSubsystem->SetTraitTags(ICommonUIModule::GetSettings().GetPlatformTraits());
	}
	else
	{
		UE_LOG(LogTemp, Error, TEXT("RobotGameInstance: CommonUserSubsystem 初始化失败"));
	}

	if (UCommonSessionSubsystem* SessionSubsystem = GetSubsystem<UCommonSessionSubsystem>())
	{
		UserRequestedSessionHandle = SessionSubsystem->OnUserRequestedSessionEvent.AddUObject(
			this, &ThisClass::HandleUserRequestedSession);
	}
	else
	{
		UE_LOG(LogTemp, Error, TEXT("RobotGameInstance: CommonSessionSubsystem 初始化失败"));
	}
}

void URobotGameInstance::Shutdown()
{
	if (UserRequestedSessionHandle.IsValid())
	{
		if (UCommonSessionSubsystem* SessionSubsystem = GetSubsystem<UCommonSessionSubsystem>())
		{
			SessionSubsystem->OnUserRequestedSessionEvent.Remove(UserRequestedSessionHandle);
		}
		UserRequestedSessionHandle.Reset();
	}

	PendingRequestedSession = nullptr;
	Super::Shutdown();
}

void URobotGameInstance::ReturnToMainMenu()
{
	ResetUserAndSessionState();
	Super::ReturnToMainMenu();
}

void URobotGameInstance::ResetUserAndSessionState()
{
	PendingRequestedSession = nullptr;
	// 先取消未完成的世界请求，再清理档案与身份，防止异步回调引用旧账号。
	if (UWorldSessionSubsystem* WorldSessions = GetSubsystem<UWorldSessionSubsystem>())
	{
		WorldSessions->ResetLocalSessionState();
	}
	if (UCharacterProfileSubsystem* CharacterProfiles =
		GetSubsystem<UCharacterProfileSubsystem>())
	{
		CharacterProfiles->ResetLocalProfileState();
	}
	if (UWorldContextSubsystem* WorldContextSubsystem = GetSubsystem<UWorldContextSubsystem>())
	{
		WorldContextSubsystem->ClearCurrentWorld();
	}

	if (UCommonUserSubsystem* UserSubsystem = GetSubsystem<UCommonUserSubsystem>())
	{
		UserSubsystem->ResetUserState();
	}

	if (UCommonSessionSubsystem* SessionSubsystem = GetSubsystem<UCommonSessionSubsystem>())
	{
		SessionSubsystem->CleanUpSessions();
	}
}

void URobotGameInstance::HandleUserRequestedSession(const FPlatformUserId& PlatformUserId,
	UCommonSession_SearchResult* RequestedSession,
	const FOnlineResultInformation& RequestedSessionResult)
{
	if (!RequestedSession)
	{
		UE_LOG(LogTemp, Error, TEXT("RobotGameInstance: 平台用户 %d 请求加入会话失败：%s"),
			PlatformUserId.GetInternalId(), *RequestedSessionResult.ErrorText.ToString());
		return;
	}

	// 搜索结果由平台层持有时间有限，先在 GameInstance 中保活再交给世界会话模块。
	PendingRequestedSession = RequestedSession;
	UWorldSessionSubsystem* WorldSessions = GetSubsystem<UWorldSessionSubsystem>();
	if (!WorldSessions)
	{
		UE_LOG(LogTemp, Warning, TEXT("RobotGameInstance: 当前尚不能处理外部会话邀请"));
		return;
	}

	UCommonSession_SearchResult* SessionToJoin = PendingRequestedSession;
	PendingRequestedSession = nullptr;
	WorldSessions->Req_JoinInvitedWorld(SessionToJoin);
}
