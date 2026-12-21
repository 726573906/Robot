// Copyright Epic Games, Inc. All Rights Reserved.

#include "Robot.h"
#include "Modules/ModuleManager.h"

IMPLEMENT_PRIMARY_GAME_MODULE( FDefaultGameModuleImpl, Robot, "Robot" );

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/GameInstance.h"
#include "Misc/AutomationTest.h"
#include "Robot/Core/SaveGame/BaseSaveGame.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "Robot/Modules/Buildings/SaveGame/BuildingDataSaveGame.h"
#include "Robot/Modules/Pet/SaveGame/PetSaveGame.h"
#include "Robot/Modules/Chest/Data/TreasureChestSaveGame.h"
#include "Robot/Modules/Items/SaveGame/ItemSaveGame.h"
#include "Robot/Modules/Task/BaseTaskComponent.h"
#include "Robot/Modules/Task/Cfgs/MainTaskConfig.h"
#include "Robot/Modules/Task/TaskTypes.h"
#include "Robot/Modules/TalentTree/TalentTreeTypes.h"
#include "Robot/Modules/TalentTree/TalentTreeSubsystem.h"
#include "Robot/Modules/TalentTree/Attribute/TalentAttributeContainer.h"
#include "Robot/Core/Character/Attribute/Tags/RobotAttributeTags.h"
#include "Robot/Modules/TalentTree/Tags/TalentFunctionTags.h"
#include "Robot/Core/Character/Attribute/RobotAttributeSystemSettings.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRobotBaseSaveValidationTest,
	"Robot.Cpp.SaveGame.BaseValidation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRobotBaseSaveValidationTest::RunTest(const FString& Parameters)
{
	UBaseSaveGame* Save = NewObject<UBaseSaveGame>();
	TestTrue(TEXT("Fresh base save is valid"), Save->ValidateSaveData());
	Save->SaveRevision = -1;
	TestFalse(TEXT("Negative revision is rejected"), Save->ValidateSaveData());
	Save->SaveRevision = 0;
	Save->SchemaVersion = UBaseSaveGame::CurrentSchemaVersion - 1;
	TestFalse(TEXT("Legacy schema is explicitly rejected"), Save->ValidateSaveData());
	Save->SchemaVersion = UBaseSaveGame::CurrentSchemaVersion + 1;
	TestFalse(TEXT("Unknown schema is rejected"), Save->ValidateSaveData());
	Save->SchemaVersion = UBaseSaveGame::CurrentSchemaVersion;
	Save->PlayerAccountId = TEXT("not-a-guid");
	TestFalse(TEXT("Malformed permanent player identity is rejected"), Save->ValidateSaveData());
	Save->PlayerAccountId = TEXT("11111111-1111-1111-1111-111111111111");
	TestTrue(TEXT("Valid permanent player identity is accepted"), Save->ValidateSaveData());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRobotSaveChangeStateTest,
	"Robot.Cpp.SaveGame.ChangeState",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRobotSaveChangeStateTest::RunTest(const FString& Parameters)
{
	FRobotSaveSlotState State;
	TestFalse(TEXT("Fresh state has no uncommitted data"), State.HasUncommittedData());
	TestFalse(TEXT("Fresh state does not need a snapshot"), State.NeedsNewSnapshot());

	State.RecordBusinessChange();
	TestTrue(TEXT("Business change requests a snapshot"), State.NeedsNewSnapshot());
	const uint64 FirstSerial = State.SaveDataChangeSerial;
	State.ActiveSnapshotChangeSerial = FirstSerial;
	State.BeginSavingSnapshot();
	TestTrue(TEXT("Saving state remains uncommitted until verified"), State.HasUncommittedData());
	TestFalse(TEXT("Unchanged in-flight data does not queue a duplicate snapshot"), State.NeedsNewSnapshot());

	State.RecordBusinessChange();
	TestTrue(TEXT("Change during save requires a newer snapshot"), State.NeedsNewSnapshot());
	TestTrue(TEXT("Old snapshot cannot clear a newer change"), State.CompleteSuccessfulSnapshot(true));
	TestTrue(TEXT("Newer change remains pending"), State.NeedsNewSnapshot());

	State.ActiveSnapshotChangeSerial = State.SaveDataChangeSerial;
	State.BeginSavingSnapshot();
	TestFalse(TEXT("Matching snapshot can commit cleanly"), State.CompleteSuccessfulSnapshot(true));
	TestFalse(TEXT("Verified matching snapshot becomes clean"), State.HasUncommittedData());

	State.MarkSnapshotFailed();
	TestTrue(TEXT("Failed snapshot remains pending for the next save event"), State.NeedsNewSnapshot());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRobotSaveCommitBaselineTest,
	"Robot.Cpp.SaveGame.CommitBaseline",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRobotSaveCommitBaselineTest::RunTest(const FString& Parameters)
{
	UGameInstance* GameInstance = NewObject<UGameInstance>(GetTransientPackage());
	USaveGameSubsystem* Subsystem = NewObject<USaveGameSubsystem>(GameInstance);
	UBaseSaveGame* Working = NewObject<UBaseSaveGame>();
	Working->PlayerAccountId = TEXT("11111111-1111-1111-1111-111111111111");
	Working->SaveRevision = 4;
	Working->SavedAtUnixSeconds = 100;
	Working->LastWriterDeviceId = TEXT("WorkingDevice");
	TestTrue(TEXT("Working hash can be generated"), Working->RefreshIntegrityHash());

	UBaseSaveGame* Persisted = DuplicateObject<UBaseSaveGame>(Working, GetTransientPackage());
	Persisted->SaveRevision = 5;
	Persisted->SavedAtUnixSeconds = 200;
	Persisted->LastWriterDeviceId = TEXT("PersistedDevice");
	TestTrue(TEXT("Persisted hash can be generated"), Persisted->RefreshIntegrityHash());

	TestTrue(TEXT("Persisted metadata can be applied"),
		Subsystem->ApplyPersistedMetadata(Working, Persisted, false));
	TestEqual(TEXT("Working revision is synchronized after commit"), Working->SaveRevision, Persisted->SaveRevision);
	TestEqual(TEXT("Working device metadata is synchronized after commit"),
		Working->LastWriterDeviceId, Persisted->LastWriterDeviceId);

	Working->PlayerAccountId = TEXT("22222222-2222-2222-2222-222222222222");
	TestTrue(TEXT("Changed working object keeps the persisted revision baseline"),
		Subsystem->ApplyPersistedMetadata(Working, Persisted, true));
	TestEqual(TEXT("Working revision is synchronized"), Working->SaveRevision, Persisted->SaveRevision);
	TestTrue(TEXT("Changed working object receives a valid hash"), Working->HasValidIntegrityHash());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRobotInventorySaveValidationTest,
	"Robot.Cpp.Inventory.SaveValidation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRobotInventorySaveValidationTest::RunTest(const FString& Parameters)
{
	UItemSaveGame* Save = NewObject<UItemSaveGame>();
	FItemData Item;
	Item.Slot = 0;
	Item.ItemId = TEXT("Automation.TestItem");
	Item.Count = 1;
	Save->SetItemDatas({Item});
	TestTrue(TEXT("Positive item entry is valid"), Save->ValidateSaveData());

	Item.Count = -1;
	Save->SetItemDatas({Item});
	TestFalse(TEXT("Negative item count is rejected"), Save->ValidateSaveData());

	Item.Count = 1;
	FItemData Duplicate = Item;
	Duplicate.ItemId = TEXT("Automation.OtherItem");
	Save->SetItemDatas({Item, Duplicate});
	TestFalse(TEXT("Duplicate inventory slot is rejected"), Save->ValidateSaveData());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRobotTalentPermissionPoolTest,
	"Robot.Cpp.TalentTree.PermissionPool",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRobotTalentPermissionPoolTest::RunTest(const FString& Parameters)
{
	const FGameplayTag Node = FGameplayTag::RequestGameplayTag(TEXT("TalentTree.Node"));
	FRobotTalentPermissionPool Pool;
	TestFalse(TEXT("Fresh pool does not own the node"), Pool.Contains(Node));
	TestEqual(TEXT("Fresh pool returns INDEX_NONE"), Pool.FindLevel(Node), INDEX_NONE);
	Pool.SetLevel(Node, 0);
	TestTrue(TEXT("Level zero is an owned permission"), Pool.Contains(Node));
	TestEqual(TEXT("Level zero is retained"), Pool.FindLevel(Node), 0);
	Pool.SetLevel(Node, 2);
	TestEqual(TEXT("Permission level can advance"), Pool.FindLevel(Node), 2);
	Pool.SetLevel(Node, -1);
	TestEqual(TEXT("Negative level is rejected"), Pool.FindLevel(Node), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRobotTalentAttributeContainerTest,
	"Robot.Cpp.TalentTree.AttributeContainer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRobotTalentAttributeContainerTest::RunTest(const FString& Parameters)
{
	UTalentAttributeContainer* Attributes = NewObject<UTalentAttributeContainer>();
	TMap<FGameplayTag, float> Values;
	Values.Add(RobotAttributeTags::XAttrKey_Base_PowerOutput, 8.0f);
	TestTrue(TEXT("Talent contribution is accepted"), Attributes->InitCurrentAttribute(Values));
	TestEqual(TEXT("Talent contribution stays in the talent container"),
		Attributes->GetCurrentXAttr(RobotAttributeTags::XAttrKey_Base_PowerOutput), 8.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRobotTalentDropBoundaryTest,
	"Robot.Cpp.TalentTree.DropBoundary",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRobotTalentDropBoundaryTest::RunTest(const FString& Parameters)
{
	FRandomStream Random(12345);
	TestEqual(TEXT("Zero probability drops nothing"),
		UTalentTreeSubsystem::RollTalentItemDropCount(10, 0.0f, Random), static_cast<int64>(0));
	TestEqual(TEXT("Full probability drops all items"),
		UTalentTreeSubsystem::RollTalentItemDropCount(10, 1.0f, Random), static_cast<int64>(10));
	TestEqual(TEXT("Invalid item count drops nothing"),
		UTalentTreeSubsystem::RollTalentItemDropCount(0, 1.0f, Random), static_cast<int64>(0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRobotTalentFunctionAndLoadTest,
	"Robot.Cpp.TalentTree.FunctionAndLoad",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRobotTalentFunctionAndLoadTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Core slot function is registered"), TalentFunctionTags::IsTalentFunction(TalentFunctionTags::CoreSlots));
	TestTrue(TEXT("Inventory slot function is registered"), TalentFunctionTags::IsTalentFunction(TalentFunctionTags::InventorySlots));
	TestTrue(TEXT("Carry capacity function is registered"), TalentFunctionTags::IsTalentFunction(TalentFunctionTags::CarryCapacity));
	URobotAttributeSystemSettings* Settings = NewObject<URobotAttributeSystemSettings>();
	FRobotLoadSpeedInterval Normal;
	Normal.MinLoadRatio = 0.0f;
	Normal.MaxLoadRatio = 0.8f;
	Normal.MoveSpeedMultiplier = 1.0f;
	FRobotLoadSpeedInterval Heavy;
	Heavy.MinLoadRatio = 0.8f;
	Heavy.MaxLoadRatio = 1.2f;
	Heavy.MoveSpeedMultiplier = 0.6f;
	Settings->LoadSpeedIntervals = {Normal, Heavy};
	TestEqual(TEXT("Normal load keeps speed"), Settings->GetLoadSpeedMultiplier(0.5f), 1.0f);
	TestEqual(TEXT("Heavy load reduces speed"), Settings->GetLoadSpeedMultiplier(1.0f), 0.6f);
	TestEqual(TEXT("Unconfigured overload stops movement"), Settings->GetLoadSpeedMultiplier(2.0f), 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRobotTaskSaveValidationTest,
	"Robot.Cpp.Task.SaveValidation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRobotTaskSaveValidationTest::RunTest(const FString& Parameters)
{
	UTaskSaveGame* Save = NewObject<UTaskSaveGame>();
	FTaskProgress Progress;
	Progress.TaskId = TEXT("Automation.Task");
	Progress.State = ETaskState::Progressing;
	Progress.Progress = 1;
	FTaskProgressCollection Collection;
	Collection.Progresses.Add(Progress);
	Save->ProgressByComponent.Add(TEXT("Automation"), Collection);
	TestTrue(TEXT("Valid task progress is accepted"), Save->ValidateSaveData());

	Collection.Progresses.Add(Progress);
	Save->ProgressByComponent[TEXT("Automation")] = Collection;
	TestFalse(TEXT("Duplicate task id is rejected"), Save->ValidateSaveData());

	UTaskSaveGame* WorldSave = NewObject<UTaskSaveGame>();
	FTaskProgress WorldProgress;
	WorldProgress.TaskId = TEXT("Automation.Purification");
	WorldProgress.Progress = 1;
	WorldProgress.State = ETaskState::Completed;
	WorldSave->WorldTaskProgress.Add(WorldProgress.TaskId, WorldProgress);
	TestTrue(TEXT("Completed world purification progress is valid"), WorldSave->ValidateSaveData());
	WorldSave->WorldTaskProgress[WorldProgress.TaskId].TaskId = TEXT("Mismatched.Task");
	TestFalse(TEXT("World task map key must match task id"), WorldSave->ValidateSaveData());

	UTaskSaveGame* TransactionSave = NewObject<UTaskSaveGame>();
	FTaskItemConsumptionJournal Journal;
	Journal.TransactionId = TEXT("TaskConsume|Automation|Tasks|Submit|1");
	Journal.ComponentKey = TEXT("Automation");
	Journal.TaskId = TEXT("Automation.Submit");
	Journal.ItemId = TEXT("Automation.RequiredItem");
	Journal.Count = 2;
	Journal.PreviousProgress.TaskId = Journal.TaskId;
	Journal.PreviousProgress.State = ETaskState::Progressing;
	Journal.TargetProgress = Journal.PreviousProgress;
	Journal.TargetProgress.Progress = 2;
	Journal.TargetProgress.State = ETaskState::PreCompleted;
	FItemData OriginalItem;
	OriginalItem.Slot = 0;
	OriginalItem.ItemId = Journal.ItemId;
	OriginalItem.Count = 2;
	Journal.OriginalItems.Add(OriginalItem);
	TransactionSave->PendingItemConsumptions.Add(Journal.TransactionId, Journal);
	TestTrue(TEXT("Valid task item-consumption journal is accepted"), TransactionSave->ValidateSaveData());
	TransactionSave->PendingItemConsumptions.CreateIterator().Value().Count = 0;
	TestFalse(TEXT("Task item-consumption journal rejects a zero item count"),
		TransactionSave->ValidateSaveData());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRobotTaskTypeContractTest,
	"Robot.Cpp.Task.TypeContract",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRobotTaskTypeContractTest::RunTest(const FString& Parameters)
{
	const TArray<FName> Types = {
		RobotTaskTypes::HoldItemKillMonster, RobotTaskTypes::HoldItemTalkNPC,
		RobotTaskTypes::CompleteMainTalkNPC, RobotTaskTypes::SubmitItem,
		RobotTaskTypes::KillMonster, RobotTaskTypes::Build, RobotTaskTypes::Harvest,
		RobotTaskTypes::Purify, RobotTaskTypes::CompleteDailyCount, RobotTaskTypes::ReachCurrency
	};
	TSet<FName> UniqueTypes;
	for (const FName Type : Types)
	{
		TestFalse(TEXT("Built-in task type is not None"), Type.IsNone());
		UniqueTypes.Add(Type);
	}
	TestEqual(TEXT("All ten built-in task types are unique"), UniqueTypes.Num(), 10);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRobotTaskTriggerContractTest,
	"Robot.Cpp.Task.TriggerContract",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRobotTaskTriggerContractTest::RunTest(const FString& Parameters)
{
	FMainTaskConfig Config;
	Config.TaskId = TEXT("Automation.Trigger");
	int32 ProgressDelta = 0;

	Config.TaskType = RobotTaskTypes::KillMonster.ToString();
	Config.Data1 = TEXT("Monster.Wolf");
	TestTrue(TEXT("Kill matches the stable MonsterId"), UBaseTaskComponent::MatchesGameplayEvent(Config,
		RobotTaskEvents::Kill, TEXT("Monster.Wolf"), true, false, 1, ProgressDelta));
	TestFalse(TEXT("Kill rejects a reward id or unrelated id"), UBaseTaskComponent::MatchesGameplayEvent(Config,
		RobotTaskEvents::Kill, TEXT("Reward.Wolf"), true, false, 1, ProgressDelta));

	Config.TaskType = RobotTaskTypes::HoldItemKillMonster.ToString();
	Config.Data2 = TEXT("Monster.Wolf");
	TestFalse(TEXT("Hold-item kill requires its configured item"),
		UBaseTaskComponent::MatchesGameplayEvent(Config, RobotTaskEvents::Kill,
			TEXT("Monster.Wolf"), false, false, 1, ProgressDelta));
	TestTrue(TEXT("Hold-item kill advances when its item is present"),
		UBaseTaskComponent::MatchesGameplayEvent(Config, RobotTaskEvents::Kill,
			TEXT("Monster.Wolf"), true, false, 1, ProgressDelta));

	Config.TaskType = RobotTaskTypes::Build.ToString();
	Config.Data1 = TEXT("Building.Forge");
	TestTrue(TEXT("Building completion matches its configured item id"),
		UBaseTaskComponent::MatchesGameplayEvent(Config, RobotTaskEvents::Building,
			TEXT("Building.Forge"), true, false, 1, ProgressDelta));

	Config.TaskType = RobotTaskTypes::Harvest.ToString();
	Config.Data1 = TEXT("Harvest.Iron");
	TestTrue(TEXT("Harvest completion matches its reward key"),
		UBaseTaskComponent::MatchesGameplayEvent(Config, RobotTaskEvents::Harvest,
			TEXT("Harvest.Iron"), true, false, 1, ProgressDelta));

	Config.TaskType = RobotTaskTypes::HoldItemTalkNPC.ToString();
	Config.Data2 = TEXT("NPC.Blacksmith");
	TestFalse(TEXT("Hold-item talk requires the configured item"),
		UBaseTaskComponent::MatchesGameplayEvent(Config, RobotTaskEvents::TalkNPC,
			TEXT("NPC.Blacksmith"), false, false, 1, ProgressDelta));
	TestTrue(TEXT("Hold-item talk advances when the item is present"),
		UBaseTaskComponent::MatchesGameplayEvent(Config, RobotTaskEvents::TalkNPC,
			TEXT("NPC.Blacksmith"), true, false, 1, ProgressDelta));

	Config.TaskType = RobotTaskTypes::CompleteMainTalkNPC.ToString();
	Config.Data2 = TEXT("NPC.Guide");
	TestFalse(TEXT("Main-talk task requires its prerequisite task"),
		UBaseTaskComponent::MatchesGameplayEvent(Config, RobotTaskEvents::TalkNPC,
			TEXT("NPC.Guide"), true, false, 1, ProgressDelta));
	TestTrue(TEXT("Main-talk task advances after its prerequisite"),
		UBaseTaskComponent::MatchesGameplayEvent(Config, RobotTaskEvents::TalkNPC,
			TEXT("NPC.Guide"), true, true, 1, ProgressDelta));

	Config.TaskType = RobotTaskTypes::Purify.ToString();
	Config.Data1 = TEXT("Purification.North");
	TestTrue(TEXT("Purification matches its stable area id"),
		UBaseTaskComponent::MatchesGameplayEvent(Config, RobotTaskEvents::Purify,
			TEXT("Purification.North"), true, false, 1, ProgressDelta));

	Config.TaskType = RobotTaskTypes::CompleteDailyCount.ToString();
	TestTrue(TEXT("Daily completion advances the daily-count task"),
		UBaseTaskComponent::MatchesGameplayEvent(Config, RobotTaskEvents::DailyCompleted,
			TEXT("Daily.Any"), true, false, 1, ProgressDelta));

	Config.Category = ETaskCategory::Achievement;
	Config.TaskType = TEXT("Achievement");
	Config.Data1 = TEXT("Main.One|Main.Two");
	TestTrue(TEXT("Achievement matches a configured completed task id"),
		UBaseTaskComponent::MatchesGameplayEvent(Config, RobotTaskEvents::TaskCompleted,
			TEXT("Main.Two"), true, false, 1, ProgressDelta));
	TestFalse(TEXT("Achievement rejects an unrelated completed task id"),
		UBaseTaskComponent::MatchesGameplayEvent(Config, RobotTaskEvents::TaskCompleted,
			TEXT("Main.Three"), true, false, 1, ProgressDelta));

	Config.Category = ETaskCategory::Daily;
	Config.TaskType = RobotTaskTypes::ReachCurrency.ToString();
	Config.Data1 = TEXT("100");
	Config.TargetCount = 3;
	TestFalse(TEXT("Currency below threshold does not advance"),
		UBaseTaskComponent::MatchesGameplayEvent(Config, RobotTaskEvents::Currency,
			TEXT("99"), true, false, 1, ProgressDelta));
	TestTrue(TEXT("Currency at threshold advances"),
		UBaseTaskComponent::MatchesGameplayEvent(Config, RobotTaskEvents::Currency,
			TEXT("100"), true, false, 1, ProgressDelta));
	TestEqual(TEXT("Currency completes its configured target in one event"), ProgressDelta, 3);
	TestFalse(TEXT("The native fallback task component is constructible"),
		UBaseTaskComponent::StaticClass()->HasAnyClassFlags(CLASS_Abstract));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRobotBuildingSaveValidationTest,
	"Robot.Cpp.Building.SaveValidation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRobotBuildingSaveValidationTest::RunTest(const FString& Parameters)
{
	UBuildingDataSaveGame* Save = NewObject<UBuildingDataSaveGame>();
	FBuildingDatas Group;
	Group.Building.UniqueId = TEXT("Automation.Building.1");
	Group.Building.ItemId = TEXT("Automation.BuildingItem");
	Group.Building.MaxHealth = 100.0f;
	Group.Building.CurrentHealth = 100.0f;
	Save->ServerCreatedUnixTime = 1;
	Save->Buildings.Add(Group);
	TestTrue(TEXT("Valid building root is accepted"), Save->ValidateSaveData());

	Save->Buildings.Add(Group);
	TestFalse(TEXT("Duplicate building id is rejected"), Save->ValidateSaveData());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRobotPetSaveValidationTest,
	"Robot.Cpp.Pet.SaveValidation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRobotPetSaveValidationTest::RunTest(const FString& Parameters)
{
	UPetSaveGame* Save = NewObject<UPetSaveGame>();
	Save->LastEventTriggerUnixSeconds.Add(FName(TEXT("PetEvent.Welcome")), 100);
	TestTrue(TEXT("Valid pet event timestamp is accepted"), Save->ValidateSaveData());
	TestFalse(TEXT("Event cannot trigger at the cooldown boundary"), Save->CanTriggerEvent(
		FName(TEXT("PetEvent.Welcome")), 160, 60.0f));
	TestTrue(TEXT("Event can trigger after cooldown"), Save->CanTriggerEvent(
		FName(TEXT("PetEvent.Welcome")), 161, 60.0f));
	Save->LastEventTriggerUnixSeconds.Add(FName(TEXT("PetEvent.Invalid")), -1);
	TestFalse(TEXT("Negative pet event timestamp is rejected"), Save->ValidateSaveData());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRobotChestSaveValidationTest,
	"Robot.Cpp.Chest.SaveValidation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRobotChestSaveValidationTest::RunTest(const FString& Parameters)
{
	UTreasureChestSaveGame* Save = NewObject<UTreasureChestSaveGame>();
	FTreasureChestData Chest;
	Chest.UniqueId = TEXT("Automation.Chest.1");
	FItemData Item;
	Item.Slot = 0;
	Item.ItemId = TEXT("Automation.Loot");
	Item.Count = 1;
	Chest.ItemDatas.Add(Item);
	Save->SetChestData(Chest);
	TestTrue(TEXT("Valid chest contents are accepted"), Save->ValidateSaveData());

	Chest.bDepleted = true;
	Save->SetChestData(Chest);
	TestFalse(TEXT("Depleted chest cannot retain items"), Save->ValidateSaveData());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRobotInventorySlotDeltaTest,
	"Robot.Cpp.Inventory.SlotDelta",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRobotInventorySlotDeltaTest::RunTest(const FString& Parameters)
{
	FItemData Before;
	Before.Slot = 3;
	Before.ItemId = TEXT("Automation.OldItem");
	Before.Count = 4;

	FItemData After = Before;
	After.Count = 6;
	TArray<FItemData> Delta = UItemSaveGame::ComputeSlotDelta({Before}, {After});
	TestEqual(TEXT("Count-only change produces one delta"), Delta.Num(), 1);
	if (Delta.Num() == 1)
	{
		TestEqual(TEXT("Delta keeps the item id"), Delta[0].ItemId, After.ItemId);
		TestEqual(TEXT("Delta is the applied amount"), Delta[0].Count, int64(2));
	}

	After = Before;
	After.ItemId = TEXT("Automation.NewItem");
	Delta = UItemSaveGame::ComputeSlotDelta({Before}, {After});
	TestEqual(TEXT("Item replacement produces two deltas"), Delta.Num(), 2);
	if (Delta.Num() == 2)
	{
		TestTrue(TEXT("Old item is removed first"),
			Delta[0].Count < 0 && Delta[0].ItemId == Before.ItemId);
		TestTrue(TEXT("New item is added second"),
			Delta[1].Count > 0 && Delta[1].ItemId == After.ItemId);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRobotInventoryReceiptValidationTest,
	"Robot.Cpp.Inventory.ReceiptValidation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRobotInventoryReceiptValidationTest::RunTest(const FString& Parameters)
{
	UItemSaveGame* Save = NewObject<UItemSaveGame>();
	const FString First = TEXT("11111111-1111-1111-1111-111111111111");
	const FString Second = TEXT("22222222-2222-2222-2222-222222222222");
	Save->AddAppliedStorageTransfer(First);
	TestTrue(TEXT("Receipt with empty delta is valid"), Save->ValidateSaveData());
	Save->AddAppliedStorageTransfer(Second);
	TestTrue(TEXT("Earlier receipt is superseded by a newer transaction"),
		Save->HasNewerAppliedTransaction(First));

	FItemData InvalidChange;
	InvalidChange.Slot = 0;
	InvalidChange.Count = 1;
	Save->AddAppliedStorageTransfer(TEXT("33333333-3333-3333-3333-333333333333"), {InvalidChange});
	TestFalse(TEXT("Delta entry without item id is rejected"), Save->ValidateSaveData());
	return true;
}

#endif
