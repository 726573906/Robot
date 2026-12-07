
#pragma once
#include "Logging/LogMacros.h"

class UObject;

ROBOT_API DECLARE_LOG_CATEGORY_EXTERN(LogRobot, Log, All);

ROBOT_API DECLARE_LOG_CATEGORY_EXTERN(LogRobotExperience, Log, All);

ROBOT_API FString GetClientServerContextString(UObject* ContextObject = nullptr);
