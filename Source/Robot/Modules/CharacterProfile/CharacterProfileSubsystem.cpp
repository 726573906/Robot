#include "CharacterProfileSubsystem.h"

#include "Robot/Core/Prompt/RobotPromptSubsystem.h"

#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "Robot/Core/GameMode/RobotGameMode.h"
#include "Robot/Core/Player/RobotPlayerController.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Core/SaveGame/Tags/RobotSaveGameTags.h"
#include "Robot/Modules/CharacterProfile/SaveGame/CharacterProfileSaveGame.h"
#include "Robot/Modules/Login/ServerSubsystem.h"
#include "Robot/Modules/World/WorldContextSubsystem.h"
#include "Robot/Modules/World/WorldRegistrySubsystem.h"

namespace
{
	const FName CharacterProfileSaveParticipant(TEXT("CharacterProfile"));
}

void UCharacterProfileSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	OnCharacterProfileLoaded.AddDynamic(this, &UCharacterProfileSubsystem::HandleLocalProfilePrompt);
	OnCharacterCreated.AddDynamic(this, &UCharacterProfileSubsystem::HandleCharacterCreatedPrompt);
	BindServer(Collection);
}

void UCharacterProfileSubsystem::Deinitialize()
{
	OnCharacterProfileLoaded.RemoveDynamic(this, &UCharacterProfileSubsystem::HandleLocalProfilePrompt);
	OnCharacterCreated.RemoveDynamic(this, &UCharacterProfileSubsystem::HandleCharacterCreatedPrompt);
	if (UGameInstance* GameInstance = GetGameInstance())
	{
		if (UServerSubsystem* Server = GameInstance->GetSubsystem<UServerSubsystem>())
		{
			Server->OnServerStartGame.RemoveAll(this);
			Server->OnServerQuitGame.RemoveAll(this);
			Server->OnServerPlayerReady.RemoveAll(this);
		}
	}
	Super::Deinitialize();
}

void UCharacterProfileSubsystem::HandleLocalProfilePrompt(const bool bSucceeded, const bool bHasCharacter,
	const FRobotCharacterProfile& Profile)
{
	(void)bHasCharacter;
	(void)Profile;
	if (bSucceeded)
	{
		return;
	}
	if (URobotPromptSubsystem* PromptSubsystem = GetGameInstance()
		? GetGameInstance()->GetSubsystem<URobotPromptSubsystem>() : nullptr)
	{
		PromptSubsystem->ShowPrompt(TEXT("CharacterProfile.LoadFailed"),
			NSLOCTEXT("RobotPrompt", "CharacterProfileLoadFailed",
				"角色档案读取失败：账号身份无效、存档不可用或读取服务异常。"));
	}
}

void UCharacterProfileSubsystem::HandleCharacterCreatedPrompt(const bool bSucceeded,
	const FRobotCharacterProfile& Profile, const FText& Message)
{
	(void)Profile;
	if (URobotPromptSubsystem* PromptSubsystem = GetGameInstance()
		? GetGameInstance()->GetSubsystem<URobotPromptSubsystem>() : nullptr)
	{
		PromptSubsystem->ShowPrompt(
			bSucceeded ? FName(TEXT("CharacterProfile.CreateSucceeded")) : FName(TEXT("CharacterProfile.CreateFailed")),
			Message.IsEmpty()
				? NSLOCTEXT("RobotPrompt", "CharacterProfileCreateFailed", "角色创建失败，请检查名称和存档状态。")
				: Message,
			bSucceeded ? ERobotPromptSeverity::Success : ERobotPromptSeverity::Error);
	}
}

void UCharacterProfileSubsystem::ResetLocalProfileState()
{
	// 递增请求代次，使账号切换前已经发出的异步读写回调自动失效。
	++LocalProfileRequestGeneration;
	LocalProfileState = ERobotCharacterProfileState::Unloaded;
	LocalProfile = FRobotCharacterProfile();
	bLocalCreateInProgress = false;
}

void UCharacterProfileSubsystem::BindServer(FSubsystemCollectionBase& Collection)
{
	UServerSubsystem* Server = Collection.InitializeDependency<UServerSubsystem>();
	Server->RegisterSaveParticipant(CharacterProfileSaveParticipant);
	Server->OnServerStartGame.AddDynamic(this, &UCharacterProfileSubsystem::OnServerStartGame);
	Server->OnServerQuitGame.AddDynamic(this, &UCharacterProfileSubsystem::OnServerQuitGame);
	Server->OnServerPlayerReady.AddDynamic(this, &UCharacterProfileSubsystem::OnServerPlayerReady);
}

bool UCharacterProfileSubsystem::NormalizeAndValidateName(const FText& InName, FString& OutName)
{
	OutName = InName.ToString().TrimStartAndEnd();
	if (OutName.IsEmpty() || OutName.Len() > 24)
	{
		return false;
	}
	for (const TCHAR Character : OutName)
	{
		if (FChar::IsControl(Character))
		{
			return false;
		}
	}
	return true;
}

void UCharacterProfileSubsystem::Req_LoadCharacterProfile()
{
	if (LocalProfileState == ERobotCharacterProfileState::Loading)
	{
		return;
	}
	if (LocalProfileState == ERobotCharacterProfileState::Ready)
	{
		OnCharacterProfileLoaded.Broadcast(true, LocalProfile.IsCreated(), LocalProfile);
		return;
	}
	const FUniqueNetIdRepl UserId = Client_GetPlatformUserId();
	if (!UserId.IsValid())
	{
		LocalProfileState = ERobotCharacterProfileState::Failed;
		OnCharacterProfileLoaded.Broadcast(false, false, LocalProfile);
		return;
	}
	LocalProfileState = ERobotCharacterProfileState::Loading;
	// 每次实际读取都使用独立代次，防止较早请求晚于新请求返回并覆盖状态。
	const uint64 RequestGeneration = ++LocalProfileRequestGeneration;
	const TWeakObjectPtr<UCharacterProfileSubsystem> WeakThis(this);
	Server_LoadSaveGame(UserId, [WeakThis, RequestGeneration](const bool bSucceeded,
		const bool bSaveNotFound, UBaseSaveGame* SaveGame)
	{
		if (UCharacterProfileSubsystem* Subsystem = WeakThis.Get();
			Subsystem && Subsystem->LocalProfileRequestGeneration == RequestGeneration)
		{
			Subsystem->FinishLocalLoad(bSucceeded, bSaveNotFound, SaveGame);
		}
	});
}

void UCharacterProfileSubsystem::FinishLocalLoad(const bool bSucceeded, const bool bSaveNotFound, UBaseSaveGame* SaveGame)
{
	if (const UCharacterProfileSaveGame* CharacterSave = Cast<UCharacterProfileSaveGame>(SaveGame))
	{
		const FRobotCharacterProfile LoadedProfile = CharacterSave->GetProfile();
		const FString ExpectedOwner = RobotPlayerIdentity::MakeKey(Client_GetPlatformUserId());
		if (!LoadedProfile.IsCreated() || LoadedProfile.OwnerId == ExpectedOwner)
		{
			LocalProfile = LoadedProfile;
			LocalProfileState = ERobotCharacterProfileState::Ready;
			OnCharacterProfileLoaded.Broadcast(true, LocalProfile.IsCreated(), LocalProfile);
			return;
		}
	}
	if (!bSucceeded)
	{
		const FUniqueNetIdRepl UserId = Client_GetPlatformUserId();
		if (UserId.IsValid() && EnsureSaveGameAfterLoad(UserId, bSucceeded, bSaveNotFound))
		{
			LocalProfile = FRobotCharacterProfile();
			LocalProfileState = ERobotCharacterProfileState::Ready;
			OnCharacterProfileLoaded.Broadcast(true, false, LocalProfile);
			return;
		}
	}
	LocalProfileState = ERobotCharacterProfileState::Failed;
	OnCharacterProfileLoaded.Broadcast(false, false, LocalProfile);
}

bool UCharacterProfileSubsystem::Req_CreateCharacter(const FText& CharacterName)
{
	if (bLocalCreateInProgress)
	{
		OnCharacterCreated.Broadcast(false, LocalProfile,
			FText::FromString(TEXT("角色正在创建，请勿重复提交。")));
		return false;
	}
	FString NormalizedName;
	if (LocalProfileState != ERobotCharacterProfileState::Ready || LocalProfile.IsCreated()
		|| !NormalizeAndValidateName(CharacterName, NormalizedName))
	{
		OnCharacterCreated.Broadcast(false, LocalProfile,
			FText::FromString(LocalProfile.IsCreated()
				? TEXT("当前账号已经创建角色，不能重复创建。")
				: TEXT("请先读取角色档案，并输入 1 到 24 个有效字符。")));
		return false;
	}
	const FUniqueNetIdRepl UserId = Client_GetPlatformUserId();
	UCharacterProfileSaveGame* SaveGame = GetSaveGame<UCharacterProfileSaveGame>(UserId);
	if (!UserId.IsValid() || !SaveGame)
	{
		OnCharacterCreated.Broadcast(false, LocalProfile,
			FText::FromString(TEXT("角色档案存储尚未准备完成。")));
		return false;
	}
	FRobotCharacterProfile NewProfile;
	NewProfile.OwnerId = RobotPlayerIdentity::MakeKey(UserId);
	NewProfile.CharacterName = FText::FromString(NormalizedName);
	NewProfile.CreatedAtUnixSeconds = FDateTime::UtcNow().ToUnixTimestamp();
	SaveGame->SetProfile(NewProfile);
	// 保存成功前不写入 LocalProfile，保证界面只能看到已经持久化的角色。
	bLocalCreateInProgress = true;
	const uint64 RequestGeneration = LocalProfileRequestGeneration;
	const TWeakObjectPtr<UCharacterProfileSubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame,
		[WeakThis, NewProfile, RequestGeneration](const bool bSucceeded)
	{
		if (UCharacterProfileSubsystem* Subsystem = WeakThis.Get())
		{
			if (Subsystem->LocalProfileRequestGeneration != RequestGeneration)
			{
				return;
			}
			Subsystem->bLocalCreateInProgress = false;
			if (bSucceeded)
			{
				Subsystem->LocalProfile = NewProfile;
			}
			else if (UCharacterProfileSaveGame* Current = Subsystem->GetSaveGame<UCharacterProfileSaveGame>(
				Subsystem->Client_GetPlatformUserId()))
			{
				Current->SetProfile(FRobotCharacterProfile());
			}
			Subsystem->OnCharacterCreated.Broadcast(bSucceeded,
				bSucceeded ? NewProfile : FRobotCharacterProfile(),
				FText::FromString(bSucceeded ? TEXT("角色创建成功。") : TEXT("角色档案保存失败。")));
		}
	});
	return true;
}

bool UCharacterProfileSubsystem::Server_GetCharacterProfile(const FUniqueNetIdRepl& UserId,
	FRobotCharacterProfile& OutProfile) const
{
	const UCharacterProfileSaveGame* SaveGame = const_cast<UCharacterProfileSubsystem*>(this)
		->GetSaveGame<UCharacterProfileSaveGame>(UserId);
	if (!UserId.IsValid() || !SaveGame || !SaveGame->GetProfile().IsCreated()
		|| SaveGame->GetProfile().OwnerId != RobotPlayerIdentity::MakeKey(UserId))
	{
		return false;
	}
	OutProfile = SaveGame->GetProfile();
	return true;
}

bool UCharacterProfileSubsystem::Server_HasCharacter(const FUniqueNetIdRepl& UserId) const
{
	FRobotCharacterProfile Profile;
	return Server_GetCharacterProfile(UserId, Profile);
}

void UCharacterProfileSubsystem::Server_ResolveCharacterForWorld(const FUniqueNetIdRepl& UserId,
	const FText& ProposedName, const FRobotCharacterResolveCallback& Callback)
{
	if (!UserId.IsValid())
	{
		if (Callback) Callback(false, FRobotCharacterProfile(), false);
		return;
	}
	FRobotCharacterProfile Existing;
	if (Server_GetCharacterProfile(UserId, Existing))
	{
		// 已有角色只允许名称完全一致的入服请求，禁止借首次创建入口覆盖角色。
		FString NormalizedName;
		const bool bMatches = NormalizeAndValidateName(ProposedName, NormalizedName)
			&& Existing.CharacterName.ToString().Equals(NormalizedName, ESearchCase::CaseSensitive);
		if (!bMatches)
		{
			if (Callback) Callback(false, Existing, false);
			return;
		}
		// 旧角色档案可能只有平台 OwnerId；首次通过服务器认证入服时补发永久玩家身份。
		if (!Existing.HasServerPlayerId())
		{
			Existing.PlayerAccountId = RobotPlayerIdentity::MakeServerPlayerId();
			if (UCharacterProfileSaveGame* SaveGame = GetSaveGame<UCharacterProfileSaveGame>(UserId))
			{
				SaveGame->SetProfile(Existing);
				const TWeakObjectPtr<UCharacterProfileSubsystem> WeakThis(this);
				Server_SaveSaveGame(UserId, SaveGame, [WeakThis, UserId, Existing, Callback](const bool bSaved)
				{
					if (UCharacterProfileSubsystem* Subsystem = WeakThis.Get(); Subsystem && bSaved)
					{
						Subsystem->Server_ActivateCharacter(UserId);
					}
					if (Callback) Callback(bSaved, bSaved ? Existing : FRobotCharacterProfile(), false);
				});
				return;
			}
		}
		Server_ActivateCharacter(UserId);
		if (Callback) Callback(true, Existing, false);
		return;
	}
	FString NormalizedName;
	if (!NormalizeAndValidateName(ProposedName, NormalizedName))
	{
		if (Callback) Callback(false, FRobotCharacterProfile(), false);
		return;
	}
	UCharacterProfileSaveGame* SaveGame = GetSaveGame<UCharacterProfileSaveGame>(UserId);
	if (!SaveGame)
	{
		InitSaveGame(UserId);
		SaveGame = GetSaveGame<UCharacterProfileSaveGame>(UserId);
	}
	if (!SaveGame)
	{
		if (Callback) Callback(false, FRobotCharacterProfile(), false);
		return;
	}
	FRobotCharacterProfile NewProfile;
	NewProfile.OwnerId = RobotPlayerIdentity::MakeKey(UserId);
	NewProfile.PlayerAccountId = RobotPlayerIdentity::MakeServerPlayerId();
	NewProfile.CharacterName = FText::FromString(NormalizedName);
	NewProfile.CreatedAtUnixSeconds = FDateTime::UtcNow().ToUnixTimestamp();
	// 服务器第一次见到该账号时，先保存角色档案，再激活 Pawn 和加载屏障。
	SaveGame->SetProfile(NewProfile);
	const TWeakObjectPtr<UCharacterProfileSubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame,
		[WeakThis, UserId, NewProfile, Callback](const bool bSucceeded)
	{
		if (UCharacterProfileSubsystem* Subsystem = WeakThis.Get())
		{
			if (bSucceeded)
			{
				Subsystem->Server_ActivateCharacter(UserId);
			}
			else if (UCharacterProfileSaveGame* Current =
				Subsystem->GetSaveGame<UCharacterProfileSaveGame>(UserId))
			{
				Current->SetProfile(FRobotCharacterProfile());
			}
		}
		if (Callback) Callback(bSucceeded, bSucceeded ? NewProfile : FRobotCharacterProfile(), true);
	});
}

void UCharacterProfileSubsystem::Server_StageIncomingCharacter(const FUniqueNetIdRepl& UserId,
	const FText& CharacterName)
{
	FString NormalizedName;
	if (!UserId.IsValid() || !NormalizeAndValidateName(CharacterName, NormalizedName))
	{
		return;
	}
	StagedIncomingCharacterNames.Add(RobotPlayerIdentity::MakeKey(UserId),
		FText::FromString(NormalizedName));
}

void UCharacterProfileSubsystem::Server_ActivateCharacter(const FUniqueNetIdRepl& UserId)
{
	FRobotCharacterProfile Profile;
	if (!Server_GetCharacterProfile(UserId, Profile) || !Profile.HasServerPlayerId())
	{
		return;
	}
	if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
	{
		if (!Server->RegisterPlayerAccountId(UserId, Profile.PlayerAccountId))
		{
			return;
		}
	}
	// 世界可能是在角色档案已有但还没有服务器玩家身份时创建的；首次进入世界后补齐房主关联。
	if (UWorldContextSubsystem* Context = GetGameInstance()->GetSubsystem<UWorldContextSubsystem>())
	{
		FRobotWorldInfo WorldInfo = Context->GetCurrentWorld();
		if (WorldInfo.CreatorPlayerAccountId.IsEmpty()
			&& WorldInfo.CreatorUserKey == RobotPlayerIdentity::MakeKey(UserId))
		{
			WorldInfo.CreatorPlayerAccountId = Profile.PlayerAccountId;
			Context->SetCurrentWorld(WorldInfo);
			if (UWorldRegistrySubsystem* Registry = GetGameInstance()->GetSubsystem<UWorldRegistrySubsystem>())
			{
				Registry->Server_UpsertWorld(WorldInfo, FRobotWriteSaveCallback());
			}
		}
	}
	if (!ActivateCharacterOnController(UserId, Profile))
	{
		UE_LOG(LogTemp, Error, TEXT("角色档案已加载，但未能为玩家创建 Pawn。UserId=%s"),
			*UserId.ToDebugString());
		if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
		{
			Server->CompletePlayerLoad(UserId, CharacterProfileSaveParticipant, false);
		}
		return;
	}
	if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
	{
		Server->CompletePlayerLoad(UserId, CharacterProfileSaveParticipant, true);
	}
}

bool UCharacterProfileSubsystem::ActivateCharacterOnController(const FUniqueNetIdRepl& UserId,
	const FRobotCharacterProfile& Profile)
{
	if (!GetWorld() || !UserId.IsValid() || !Profile.IsCreated()) return false;
	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* Controller = It->Get();
		if (Controller && Controller->PlayerState
			&& RobotPlayerIdentity::Matches(Controller->PlayerState->GetUniqueId(), UserId))
		{
			if (ARobotPlayerState* RobotState = Cast<ARobotPlayerState>(Controller->PlayerState))
			{
				RobotState->Server_SetPlayerAccountId(Profile.PlayerAccountId);
			}
			Controller->PlayerState->SetPlayerName(Profile.CharacterName.ToString());
			if (ARobotGameMode* GameMode = GetWorld()->GetAuthGameMode<ARobotGameMode>())
			{
				GameMode->Server_ActivatePlayerCharacter(Controller);
				return IsValid(Controller->GetPawn());
			}
			return false;
		}
	}
	return false;
}

void UCharacterProfileSubsystem::OnServerStartGame(const FUniqueNetIdRepl& UserId)
{
	Server_LoadSaveGame(UserId, [this, UserId](const bool bSucceeded,
		const bool bSaveNotFound, UBaseSaveGame* SaveGame)
	{
		FRobotCharacterProfile ExistingProfile;
		if (bSucceeded && Server_GetCharacterProfile(UserId, ExistingProfile))
		{
			// 已有角色以服务器存档为准，客户端旅行参数只负责证明已经完成创角流程。
			StagedIncomingCharacterNames.Remove(RobotPlayerIdentity::MakeKey(UserId));
			Server_ResolveCharacterForWorld(UserId, ExistingProfile.CharacterName,
				[this, UserId](const bool bResolved, const FRobotCharacterProfile&, const bool)
				{
					if (!bResolved)
					{
						if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
						{
							Server->CompletePlayerLoad(UserId, CharacterProfileSaveParticipant, false);
						}
					}
				});
			return;
		}
		if (const UCharacterProfileSaveGame* CharacterSave = Cast<UCharacterProfileSaveGame>(SaveGame);
			bSucceeded && CharacterSave && CharacterSave->GetProfile().IsCreated())
		{
			if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
			{
				Server->CompletePlayerLoad(UserId, CharacterProfileSaveParticipant, false);
			}
			return;
		}
		if (!bSucceeded)
		{
			// 没有角色档案时创建空存档；文件存在但损坏时隔离并停止，避免覆盖原数据。
			if (!EnsureSaveGameAfterLoad(UserId, bSucceeded, bSaveNotFound))
			{
				if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
				{
					Server->CompletePlayerLoad(UserId, CharacterProfileSaveParticipant, false);
				}
				return;
			}
		}
		const FString UserKey = RobotPlayerIdentity::MakeKey(UserId);
		FText ProposedName;
		if (StagedIncomingCharacterNames.RemoveAndCopyValue(UserKey, ProposedName))
		{
			Server_ResolveCharacterForWorld(UserId, ProposedName,
				[this, UserId](const bool bResolved, const FRobotCharacterProfile&, const bool)
				{
					if (!bResolved)
					{
						if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
						{
							Server->CompletePlayerLoad(UserId, CharacterProfileSaveParticipant, false);
						}
					}
				});
			return;
		}
		if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
		{
			Server->CompletePlayerLoad(UserId, CharacterProfileSaveParticipant, false);
		}
	});
}

void UCharacterProfileSubsystem::OnServerQuitGame(const FUniqueNetIdRepl& UserId)
{
	if (UCharacterProfileSaveGame* SaveGame = GetSaveGame<UCharacterProfileSaveGame>(UserId))
	{
		Server_SaveSaveGame(UserId, SaveGame, [this, UserId](const bool bSucceeded)
		{
			if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
			{
				Server->CompletePlayerSave(UserId, CharacterProfileSaveParticipant, bSucceeded);
			}
		});
		return;
	}
	if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
	{
		Server->CompletePlayerSave(UserId, CharacterProfileSaveParticipant, false);
	}
}

void UCharacterProfileSubsystem::OnServerPlayerReady(const FUniqueNetIdRepl& UserId,
	const bool bLoadSucceeded)
{
	if (bLoadSucceeded)
	{
		FRobotCharacterProfile Profile;
		if (Server_GetCharacterProfile(UserId, Profile))
		{
			ActivateCharacterOnController(UserId, Profile);
		}
	}
}

FString UCharacterProfileSubsystem::GetSlotName() const
{
	return RobotSaveGameTags::GetTagString(RobotSaveGameTags::SaveGame_Player_CharacterProfile);
}

TSubclassOf<UBaseSaveGame> UCharacterProfileSubsystem::GetSaveGameClass()
{
	return UCharacterProfileSaveGame::StaticClass();
}
