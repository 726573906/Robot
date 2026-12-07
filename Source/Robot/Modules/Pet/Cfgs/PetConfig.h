#pragma once

#include "CoreMinimal.h"
#include "Engine/DataTable.h"
#include "PetConfig.generated.h"

/** PetId 对应的宠物外观和服务器跟随参数。 */
USTRUCT(BlueprintType)
struct ROBOT_API FPetConfig : public FTableRowBase
{
	GENERATED_BODY()

	/** 全局唯一宠物 ID，必须与 DataTable 行名一致。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString Id;

	/** 宠物外观 Actor 类；必须继承 APetActor，后续可配置为宠物蓝图类。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FSoftClassPath AppearanceActorClass;

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="1.0"))
	float FollowDistance = 300.0f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="1.0"))
	float StopDistance = 160.0f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="1.0"))
	float TeleportDistance = 2500.0f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0.0"))
	float SpawnDistance = 140.0f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="1.0"))
	float AcceptanceRadius = 80.0f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0.05"))
	float FollowUpdateInterval = 0.25f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="1.0"))
	float MaxWalkSpeed = 420.0f;

	bool IsValid(FString* OutError = nullptr) const;
};

/** EventId 对应的全员可见文本和玩家独立冷却。 */
USTRUCT(BlueprintType)
struct ROBOT_API FPetEventConfig : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FName Id;

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(MultiLine="true"))
	FText Text;

	/** 同一玩家、同一 EventId 再次触发前必须经过的秒数。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0.0"))
	float CooldownSeconds = 60.0f;

	/** 客户端建议显示文本的秒数；模块只复制状态，不创建 UI。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0.1"))
	float DisplayDurationSeconds = 5.0f;

	bool IsValid(FString* OutError = nullptr) const;
};
