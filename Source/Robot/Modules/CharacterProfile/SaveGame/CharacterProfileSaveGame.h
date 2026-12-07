#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/BaseSaveGame.h"
#include "Robot/Modules/CharacterProfile/Data/CharacterProfile.h"
#include "CharacterProfileSaveGame.generated.h"

/** 与玩家属性、背包、核心和天赋完全独立的角色档案存档。 */
UCLASS()
class ROBOT_API UCharacterProfileSaveGame : public UBaseSaveGame
{
	GENERATED_BODY()

public:
	/** 校验空档案或完整角色档案的字段约束。 */
	virtual bool ValidateSaveData() const override;

	/** 返回只读角色档案。 */
	const FRobotCharacterProfile& GetProfile() const { return Profile; }
	/** 用已经过业务校验的档案替换当前存档内容。 */
	void SetProfile(const FRobotCharacterProfile& NewProfile) { Profile = NewProfile; }

private:
	/** 当前账号唯一角色的持久化数据。 */
	UPROPERTY()
	FRobotCharacterProfile Profile;
};
