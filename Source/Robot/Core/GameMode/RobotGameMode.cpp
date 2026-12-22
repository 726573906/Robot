// Copyright Epic Games, Inc. All Rights Reserved.

#include "RobotGameMode.h"
#include "RobotGameState.h"
#include "Robot/Core/Character/RobotCharacter.h"
#include "Robot/Core/Map/MapManagerSubsystem.h"
#include "Robot/Core/Player/RobotPlayerController.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Core/System/RobotGameSession.h"
#include "Robot/Modules/CharacterProfile/CharacterProfileSubsystem.h"
#include "Robot/Modules/Login/ServerSubsystem.h"
#include "Robot/Modules/Player/PlayerDataSubsystem.h"
#include "Robot/Modules/World/WorldContextSubsystem.h"
#include "Robot/Modules/World/WorldRegistrySubsystem.h"
#include "OnlineSubsystemTypes.h"
#include "Kismet/GameplayStatics.h"
#include "GenericPlatform/GenericPlatformHttp.h"
#include "UObject/ConstructorHelpers.h"

ARobotGameMode::ARobotGameMode(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	GameStateClass = ARobotGameState::StaticClass();
	GameSessionClass = ARobotGameSession::StaticClass();
	PlayerControllerClass = ARobotPlayerController::StaticClass();
	PlayerStateClass = ARobotPlayerState::StaticClass();
	DefaultPawnClass = ARobotCharacter::StaticClass();
	bUseSeamlessTravel = true;
}

void ARobotGameMode::InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage)
{
	Super::InitGame(MapName, Options, ErrorMessage);
	const FString WorldId = FGenericPlatformHttp::UrlDecode(UGameplayStatics::ParseOption(Options, TEXT("WorldId")));
	const FString CreatorUserKey = FGenericPlatformHttp::UrlDecode(UGameplayStatics::ParseOption(Options, TEXT("CreatorUserKey")));
	const FString CreatorPlayerAccountId = FGenericPlatformHttp::UrlDecode(UGameplayStatics::ParseOption(Options, TEXT("CreatorPlayerAccountId")));
	FGuid ParsedWorldId;
	if (FGuid::Parse(WorldId, ParsedWorldId))
	{
		if (UWorldContextSubsystem* Context = GetGameInstance()->GetSubsystem<UWorldContextSubsystem>())
		{
			if (Context->GetCurrentWorld().WorldId.IsEmpty()
				|| Context->GetCurrentWorld().WorldId == WorldId)
			{
				FRobotWorldInfo WorldInfo = Context->GetCurrentWorld();
				WorldInfo.WorldId = WorldId;
				// 服务器优先使用注册表中的房主平台身份与玩家身份，旅行 URL 只作为兼容回退，不能成为权限来源。
				if (const UWorldRegistrySubsystem* Registry = GetGameInstance()->GetSubsystem<UWorldRegistrySubsystem>();
					Registry && Registry->IsLoaded())
				{
					for (const FRobotWorldInfo& Registered : Registry->GetRegisteredWorlds())
					{
						if (Registered.WorldId == WorldId)
						{
							WorldInfo = Registered;
							Context->SetCurrentWorld(WorldInfo);
							HostTravelCharacterName = FText::FromString(FGenericPlatformHttp::UrlDecode(UGameplayStatics::ParseOption(Options, TEXT("CharacterName"))).TrimStartAndEnd());
							return;
						}
					}
				}
				if (CreatorUserKey.Len() <= 256 && (CreatorUserKey.StartsWith(TEXT("V1:"))
					|| CreatorUserKey.StartsWith(TEXT("V2:"))))
				{
					WorldInfo.CreatorUserKey = CreatorUserKey;
				}
				if (RobotPlayerIdentity::IsValidServerPlayerId(CreatorPlayerAccountId))
				{
					WorldInfo.CreatorPlayerAccountId = CreatorPlayerAccountId;
				}
				Context->SetCurrentWorld(WorldInfo);
			}
		}
		HostTravelCharacterName = FText::FromString(FGenericPlatformHttp::UrlDecode(UGameplayStatics::ParseOption(Options, TEXT("CharacterName"))).TrimStartAndEnd());
	}
}

void ARobotGameMode::PreInitializeComponents()
{
	Super::PreInitializeComponents();
}

void ARobotGameMode::InitGameState()
{
	Super::InitGameState();
}

void ARobotGameMode::PreLogin(const FString& Options, const FString& Address, const FUniqueNetIdRepl& UniqueId, FString& ErrorMessage)
{
	Super::PreLogin(Options, Address, UniqueId, ErrorMessage);
	if (ErrorMessage.IsEmpty() && GetNetMode() != NM_Standalone && !UniqueId.IsValid())
	{
		ErrorMessage = TEXT("登录身份无效，请先完成平台登录。");
	}
	if (ErrorMessage.IsEmpty() && UniqueId.IsValid())
	{
		if (const UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>())
		{
			if (ServerSubsystem->IsPlayerActive(UniqueId))
			{
				ErrorMessage = TEXT("该账号已在服务器中，或上一次退出仍在保存数据。");
			}
		}
	}
}

void ARobotGameMode::PostLogin(APlayerController* PlayerController)
{
	Super::PostLogin(PlayerController);
	if (!IsValid(PlayerController) || !IsValid(PlayerController->PlayerState))
	{
		return;
	}

	if (GetNetMode() == NM_Standalone && !PlayerController->PlayerState->GetUniqueId().IsValid())
	{
		const int32 LocalPlayerId = FMath::Max(0, PlayerController->PlayerState->GetPlayerId());
		const FString LocalUserName = FString::Printf(TEXT("LocalPlayer_%d"), LocalPlayerId);
		const FUniqueNetIdPtr LocalUserId = FUniqueNetIdString::Create(LocalUserName, FName(TEXT("RobotLocal")));
		PlayerController->PlayerState->SetUniqueId(FUniqueNetIdRepl(LocalUserId));
	}

	const FUniqueNetIdRepl& UserId = PlayerController->PlayerState->GetUniqueId();
	if (!UserId.IsValid())
	{
		const FText Reason = FText::FromString(TEXT("服务器未能解析玩家平台身份，请重新登录后连接。"));
		UE_LOG(LogTemp, Error, TEXT("PostLogin 拒绝启动玩家生命周期：Player=%s NetMode=%d 身份无效。"),
			*GetNameSafe(PlayerController), static_cast<int32>(GetNetMode()));
		PlayerController->ClientReturnToMainMenuWithTextReason(Reason);
		return;
	}
	const UWorldContextSubsystem* WorldContext = GetGameInstance()->GetSubsystem<UWorldContextSubsystem>();
	if (!WorldContext || WorldContext->GetWorldSaveNamespace().IsEmpty())
	{
		// 主菜单只提供创角和世界列表，不创建 Pawn，也不加载世界内玩家存档。
		return;
	}
	if (PlayerController->IsLocalController() && !HostTravelCharacterName.IsEmpty())
	{
		if (UCharacterProfileSubsystem* Profiles = GetGameInstance()->GetSubsystem<UCharacterProfileSubsystem>())
		{
			Profiles->Server_StageIncomingCharacter(UserId, HostTravelCharacterName);
		}
	}

	if (UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>())
	{
		if (!ServerSubsystem->StartGame(UserId))
		{
			const FText Reason = FText::FromString(TEXT("玩家数据生命周期启动失败，请稍后重新连接。"));
			UE_LOG(LogTemp, Error, TEXT("玩家生命周期启动失败：UserId=%s Player=%s"),
				*UserId.ToDebugString(), *GetNameSafe(PlayerController));
			PlayerController->ClientReturnToMainMenuWithTextReason(Reason);
		}
	}
	else
	{
		UE_LOG(LogTemp, Error, TEXT("PostLogin 找不到 ServerSubsystem：Player=%s"), *GetNameSafe(PlayerController));
		PlayerController->ClientReturnToMainMenuWithTextReason(
			FText::FromString(TEXT("服务器玩家数据服务不可用。")));
	}
}

FString ARobotGameMode::InitNewPlayer(APlayerController* NewPlayerController, const FUniqueNetIdRepl& UniqueId, const FString& Options, const FString& Portal)
{
	FString Error = Super::InitNewPlayer(NewPlayerController, UniqueId, Options, Portal);
	if (!Error.IsEmpty())
	{
		return Error;
	}
	const FString EncodedCharacterName = UGameplayStatics::ParseOption(Options, TEXT("CharacterName"));
	const FString CharacterName = FGenericPlatformHttp::UrlDecode(EncodedCharacterName).TrimStartAndEnd();
	const FString EncodedWorldId = UGameplayStatics::ParseOption(Options, TEXT("WorldId"));
	const FString WorldId = FGenericPlatformHttp::UrlDecode(EncodedWorldId);
	if (WorldId.IsEmpty())
	{
		return FString();
	}
	FGuid ParsedWorldId;
	if (CharacterName.IsEmpty() || CharacterName.Len() > 24 || !FGuid::Parse(WorldId, ParsedWorldId))
	{
		return TEXT("必须先创建角色并从有效的世界列表进入。 ");
	}
	for (const TCHAR Character : CharacterName)
	{
		if (FChar::IsControl(Character))
		{
			return TEXT("角色名称无效。 ");
		}
	}
	if (UWorldContextSubsystem* Context = GetGameInstance()->GetSubsystem<UWorldContextSubsystem>())
	{
		if (Context->GetCurrentWorld().WorldId.IsEmpty())
		{
			FRobotWorldInfo WorldInfo;
			WorldInfo.WorldId = WorldId;
			Context->SetCurrentWorld(WorldInfo);
		}
		else if (Context->GetCurrentWorld().WorldId != WorldId)
		{
			return TEXT("请求进入的世界与当前服务器不一致。 ");
		}
	}
	if (UCharacterProfileSubsystem* Profiles = GetGameInstance()->GetSubsystem<UCharacterProfileSubsystem>())
	{
		Profiles->Server_StageIncomingCharacter(UniqueId, FText::FromString(CharacterName));
	}
	return FString();
}

void ARobotGameMode::HandleStartingNewPlayer_Implementation(APlayerController* NewPlayer)
{
	// 角色档案模块读取或首次登记成功后会显式调用 Server_ActivatePlayerCharacter。
}

void ARobotGameMode::Server_ActivatePlayerCharacter(APlayerController* PlayerController)
{
	if (!HasAuthority() || !IsValid(PlayerController) || PlayerController->GetPawn())
	{
		return;
	}
	RestartPlayer(PlayerController);
	if (IsValid(PlayerController->GetPawn()) && IsValid(PlayerController->PlayerState))
	{
		if (UPlayerDataSubsystem* PlayerData = GetGameInstance()->GetSubsystem<UPlayerDataSubsystem>())
		{
			PlayerData->Server_OnPlayerCharacterActivated(PlayerController->PlayerState->GetUniqueId());
		}
	}
}

void ARobotGameMode::Logout(AController* Exiting)
{
	const ARobotPlayerController* RobotController = Cast<ARobotPlayerController>(Exiting);
	const FName ExitingDungeonMapId = RobotController ? RobotController->GetDungeonMapInUse() : NAME_None;
	FUniqueNetIdRepl UserId;
	if (IsValid(Exiting) && IsValid(Exiting->PlayerState))
	{
		UserId = Exiting->PlayerState->GetUniqueId();
	}

	if (UserId.IsValid())
	{
		if (UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>())
		{
			// Logout 表示网络连接已经失效。必须先在 PlayerState/Pawn 仍有效时同步抓取运行态并
			// 启动异步存档，然后立即执行 Super::Logout 把角色移出世界；绝不等待磁盘写入。
			// 保存失败只记录结果并释放离线生命周期，不能把已断线玩家留在“等待重试”状态。
			if (!ServerSubsystem->QuitGame(UserId, false))
			{
				UE_LOG(LogTemp, Warning, TEXT("断线玩家未能启动或接管存档流程，将继续立即移出世界：UserId=%s State=%d"),
					*UserId.ToDebugString(), static_cast<int32>(ServerSubsystem->GetPlayerLifecycleState(UserId)));
			}
		}
	}
	Super::Logout(Exiting);
	if (!ExitingDungeonMapId.IsNone())
	{
		if (UMapManagerSubsystem* MapManager = GetGameInstance()->GetSubsystem<UMapManagerSubsystem>())
		{
			MapManager->Server_TryUnloadMap(ExitingDungeonMapId, RobotController);
		}
	}
}

void ARobotGameMode::StartPlay()
{
	Super::StartPlay();
	UWorldContextSubsystem* Context = GetGameInstance()->GetSubsystem<UWorldContextSubsystem>();
	UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>();
	if (!Context || Context->GetWorldSaveNamespace().IsEmpty() || !Server || !GetWorld())
	{
		return;
	}
	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* Controller = It->Get();
		if (!Controller || !Controller->PlayerState || !Controller->PlayerState->GetUniqueId().IsValid())
		{
			continue;
		}
		const FUniqueNetIdRepl UserId = Controller->PlayerState->GetUniqueId();
		if (Controller->IsLocalController() && !HostTravelCharacterName.IsEmpty())
		{
			if (UCharacterProfileSubsystem* Profiles = GetGameInstance()->GetSubsystem<UCharacterProfileSubsystem>())
			{
				Profiles->Server_StageIncomingCharacter(UserId, HostTravelCharacterName);
			}
		}
		if (!Server->IsPlayerActive(UserId))
		{
			Server->StartGame(UserId);
		}
	}
}

ERobotWorldKickResult ARobotGameMode::KickPlayerByPlayerAccountId(APlayerController* RequestingPlayer, const FString& TargetPlayerAccountId, const FText& KickReason)
{
	if (ARobotGameSession* RobotSession = Cast<ARobotGameSession>(GameSession))
	{
		return RobotSession->KickPlayerByPlayerAccountId(RequestingPlayer, TargetPlayerAccountId, KickReason);
	}
	return ERobotWorldKickResult::TargetNotFound;
}

bool ARobotGameMode::CanKickPlayers(const APlayerController* RequestingPlayer) const
{
	const ARobotGameSession* RobotSession = Cast<ARobotGameSession>(GameSession);
	return RobotSession && RobotSession->CanKickPlayers(RequestingPlayer);
}
