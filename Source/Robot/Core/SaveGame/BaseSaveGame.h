
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/SaveGame.h"
#include "BaseSaveGame.generated.h"
/**
 * 
 */
UCLASS()
class ROBOT_API UBaseSaveGame : public ULocalPlayerSaveGame
{
	GENERATED_BODY()

public:
	static constexpr int32 CurrentSchemaVersion = 1;

	UPROPERTY()
	int32 SchemaVersion = CurrentSchemaVersion;

	UPROPERTY()
	int64 SaveRevision = 0;

	UPROPERTY()
	int64 SavedAtUnixSeconds = 0;

	/** 服务器生成的玩家身份；平台身份只用于查找/认证，玩家存档同时保存此绑定。 */
	UPROPERTY()
	FString PlayerAccountId;

	virtual bool MigrateFromSchemaVersion(int32 FromVersion) { return false; }
	virtual bool ValidateSaveData() const
	{
		if (SchemaVersion != CurrentSchemaVersion || SaveRevision < 0 || SavedAtUnixSeconds < 0)
		{
			return false;
		}
		if (!PlayerAccountId.IsEmpty())
		{
			FGuid Parsed;
			return FGuid::Parse(PlayerAccountId, Parsed) && Parsed.IsValid();
		}
		return true;
	}
};
