// Fill out your copyright notice in the Description page of Project Settings.

#include "PlayerDynamicDataSaveGame.h"

#include "Robot/Core/SaveGame/SaveDataValidation.h"
#include "Robot/Core/Character/Attribute/Tags/RobotAttributeSystemTags.h"

bool UPlayerDynamicDataSaveGame::ValidateSaveData() const
{
	if (!Super::ValidateSaveData()
		|| (RuntimeData.bHasTransform && !RobotSaveDataValidation::IsTransformValid(RuntimeData.Transform)))
	{
		return false;
	}
	for (const TPair<FGameplayTag, float>& Pair : RuntimeData.XAttribute)
	{
		if (!Pair.Key.IsValid() || !FMath::IsFinite(Pair.Value) || Pair.Value < 0.0f)
		{
			return false;
		}
	}
	if (RuntimeData.bHasTemperature && !FMath::IsFinite(RuntimeData.CurrentTemperature)) return false;
	if (!FMath::IsFinite(RuntimeData.NearDeathRemainingSeconds)
		|| RuntimeData.NearDeathRemainingSeconds < 0.0f) return false;
	if (RuntimeData.bHasDeathState && !RuntimeData.bHasTemperature) return false;
	if (!RuntimeData.bHasDeathState && RuntimeData.bHasNearDeathTimer) return false;
	if (RuntimeData.bManualReviveTransactionPending && (!RuntimeData.bHasDeathState
		|| (RuntimeData.SavedDeathState != ERobotDeathState::Death
			&& RuntimeData.SavedDeathState != ERobotDeathState::DBNO))) return false;
	FGuid ManualReviveTransactionGuid;
	if ((!RuntimeData.bManualReviveTransactionPending && !RuntimeData.ManualReviveTransactionId.IsEmpty())
		|| (!RuntimeData.ManualReviveTransactionId.IsEmpty()
			&& !FGuid::Parse(RuntimeData.ManualReviveTransactionId, ManualReviveTransactionGuid))) return false;
	if (RuntimeData.AppliedBuildingRepairTransactionIds.Num() > 64) return false;
	TSet<FString> BuildingRepairTransactions;
	for (const FString& TransactionId : RuntimeData.AppliedBuildingRepairTransactionIds)
	{
		FGuid ParsedTransaction;
		if (!FGuid::Parse(TransactionId, ParsedTransaction)
			|| BuildingRepairTransactions.Contains(TransactionId)) return false;
		BuildingRepairTransactions.Add(TransactionId);
	}
	if (RuntimeData.AppliedRecoveryItemTransactionIds.Num() > 256) return false;
	TSet<FString> RecoveryTransactions;
	for (const FString& TransactionId : RuntimeData.AppliedRecoveryItemTransactionIds)
	{
		FGuid ParsedTransaction;
		if (!FGuid::Parse(TransactionId, ParsedTransaction)
			|| RecoveryTransactions.Contains(TransactionId)) return false;
		RecoveryTransactions.Add(TransactionId);
	}
	if (!RuntimeData.bHasTemperature && !RuntimeData.ActiveBuffs.IsEmpty()) return false;
	for (const FActiveRobotBuff& Buff : RuntimeData.ActiveBuffs)
	{
		if (Buff.SourceId.IsNone() || !Buff.BuffId.IsValid() || !Buff.Type.IsValid() || Buff.Level <= 0
			|| !FMath::IsFinite(Buff.RemainingSeconds) || !FMath::IsFinite(Buff.LevelElapsedSeconds)
			|| !FMath::IsFinite(Buff.LevelChangeSecondsOverride)
			|| Buff.LevelChangeSecondsOverride < 0.0f) return false;
	}
	if (RuntimeData.bHasDeathState)
	{
		switch (RuntimeData.SavedDeathState)
		{
		case ERobotDeathState::Alive:
		case ERobotDeathState::DBNO:
		case ERobotDeathState::Immortal:
			break;
		case ERobotDeathState::Death:
			break;
		default:
			return false;
		}
		if (RuntimeData.SavedDeathState == ERobotDeathState::Death)
		{
			if (RuntimeData.bHasNearDeathTimer) return false;
			if (!RobotAttributeSystemTags::IsDeathReason(RuntimeData.SavedDeathReason)) return false;
			if (!RuntimeData.ActiveBuffs.IsEmpty()) return false;
		}
		else if (RuntimeData.SavedDeathState == ERobotDeathState::DBNO)
		{
			if (!RuntimeData.bHasNearDeathTimer
				|| RuntimeData.SavedDeathReason != RobotAttributeSystemTags::DeathReason_EnergyDepleted)
			{
				return false;
			}
		}
		else if (RuntimeData.SavedDeathReason.IsValid() || RuntimeData.bHasNearDeathTimer)
		{
			return false;
		}
	}
	else if (RuntimeData.SavedDeathReason.IsValid())
	{
		return false;
	}
	return true;
}

