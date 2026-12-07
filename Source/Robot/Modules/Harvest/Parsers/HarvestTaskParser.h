
#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Task/Cfgs/MainTaskConfig.h"
#include "Robot/Modules/Task/Parsers/BaseTaskParser.h"
#include "HarvestTaskParser.generated.h"

/**
 * 
 */
UCLASS()
class ROBOT_API UHarvestTaskParser : public UBaseTaskParser
{
	GENERATED_BODY()

public:
	void Init(FMainTaskConfig TaskCfg);
};
