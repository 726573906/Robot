#pragma once

#include "CoreMinimal.h"
#include "BaseTaskParser.h"
#include "RobotTaskParsers.generated.h"

UCLASS(BlueprintType)
class ROBOT_API UHoldItemKillMonsterTaskParser : public UBaseTaskParser
{
	GENERATED_BODY()
};

UCLASS(BlueprintType)
class ROBOT_API UHoldItemTalkNPCTaskParser : public UBaseTaskParser
{
	GENERATED_BODY()
};

UCLASS(BlueprintType)
class ROBOT_API UCompleteMainTalkNPCTaskParser : public UBaseTaskParser
{
	GENERATED_BODY()
};

UCLASS(BlueprintType)
class ROBOT_API USubmitItemTaskParser : public UBaseTaskParser
{
	GENERATED_BODY()
};

UCLASS(BlueprintType)
class ROBOT_API UKillMonsterTaskParser : public UBaseTaskParser
{
	GENERATED_BODY()
};

UCLASS(BlueprintType)
class ROBOT_API UBuildTaskParser : public UBaseTaskParser
{
	GENERATED_BODY()
};

UCLASS(BlueprintType)
class ROBOT_API UPurificationTaskParser : public UBaseTaskParser
{
	GENERATED_BODY()
};

UCLASS(BlueprintType)
class ROBOT_API UCompleteDailyCountTaskParser : public UBaseTaskParser
{
	GENERATED_BODY()
};

UCLASS(BlueprintType)
class ROBOT_API UReachCurrencyTaskParser : public UBaseTaskParser
{
	GENERATED_BODY()
};
