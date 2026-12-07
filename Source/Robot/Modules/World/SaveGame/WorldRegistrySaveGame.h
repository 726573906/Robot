#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/BaseSaveGame.h"
#include "Robot/Modules/World/Data/RobotWorldInfo.h"
#include "WorldRegistrySaveGame.generated.h"

/** 服务级世界注册表；各世界的玩法数据仍分别写入自己的 WorldId 命名空间。 */
UCLASS()
class ROBOT_API UWorldRegistrySaveGame : public UBaseSaveGame
{
	GENERATED_BODY()

public:
	/** 校验世界数量、稳定 GUID、名称、地图、容量和创建时间。 */
	virtual bool ValidateSaveData() const override;

	/** 当前服务持久化的全部世界注册记录。 */
	UPROPERTY()
	TArray<FRobotWorldInfo> Worlds;
};
