# 任务系统 C++ 接口说明

本文只描述 C++ 层的任务运行时、服务器权威流程和接入方式，不涉及蓝图或资产配置操作。

## 1. 运行时组成

- `UBaseTaskComponent`：挂在玩家 `ARobotPlayerState` 上的任务组件。保存玩家任务状态、复制当前任务到所属客户端、处理领取/交付 RPC。
- `UTaskSubsystem`：服务器任务子系统。负责玩家任务存档、玩法事件分发、游戏日刷新，以及净化任务的世界共享存档。
- `UBaseTaskParser`：客户端任务展示解析器基类。每个已创建任务在客户端对应一个解析器对象。
- `UTaskNPCInteractionComponent`：任务 NPC 的服务器校验组件。提供 NPC ID、NPC 分组和交互距离校验。
- `UPurificationInteractionComponent`：净化区域的服务器校验组件。提供净化 ID 和交互距离校验。
- `UTaskSaveGame`：任务存档。`ProgressByComponent` 是玩家进度，`WorldTaskProgress` 是净化任务的世界共享进度。

## 2. 任务分类和生命周期

| 分类 | 创建/接取 | 重复性 | 完成行为 |
| --- | --- | --- | --- |
| `Daily` | 仅在玩家与匹配 `NPCGroupId`、`SeasonId` 的 NPC 交互后创建，初始 `UnTaken` | 每游戏日 | 跨日直接从玩家任务中移除，不保留前一天状态 |
| `Main` | 每个分组只创建当前可用阶段，初始 `UnTaken` | 一次性 | 当前阶段完成并保存成功后创建下一阶段 |
| `Purification` | 自动创建并接取 | 世界一次性 | 提交材料后写入世界存档；有奖励时玩家镜像进入 `PreCompleted`，按标准领奖流程完成 |
| `Achievement` | 自动创建并接取 | 一次性 | 首次匹配主线、每日或彩蛋任务完成事件后推进 |
| `EasterEgg` | 自动创建并接取 | 一次性 | 匹配击杀/NPC 对话条件；可选持有物在最终完成时消耗 |

主线可使用显式 `PrerequisiteTaskId`，也可使用 `TaskGroupId + Stage`。使用阶段时，只有同组上一个最高阶段的全部任务均为 `Completed`，下一阶段才会创建。

所有玩法触发都只推进任务进度和状态，不会自动发放奖励。无奖励任务达到目标后进入 `Completed`，不需要调用领奖接口；有奖励任务只进入 `PreCompleted`，必须由玩家主动调用领奖接口，奖励事务和任务存档都成功后才进入 `Completed`。

成就任务的 `Data1` 可填一个来源任务 ID，也可用逗号、分号或 `|` 分隔多个来源任务 ID；留空表示任意主线、每日或彩蛋任务首次完成均可触发。

## 3. 内置 TaskType

常量位于 `RobotTaskTypes` 命名空间。每个类型都有 `UBaseTaskParser` 子类；`Harvest` 复用现有 `UHarvestTaskParser`。

| TaskType | 解析器 | Data1 | Data2 | 进度来源 |
| --- | --- | --- | --- | --- |
| `HoldItemKillMonster` | `UHoldItemKillMonsterTaskParser` | 可选物品 ID | 怪物 ID | `Kill`；最终完成时消耗 1 个物品 |
| `HoldItemTalkNPC` | `UHoldItemTalkNPCTaskParser` | 可选物品 ID | NPC ID | `TalkNPC`；最终完成时消耗 1 个物品 |
| `CompleteMainTalkNPC` | `UCompleteMainTalkNPCTaskParser` | 已完成主线任务 ID | NPC ID，可空 | `TalkNPC` |
| `SubmitItem` | `USubmitItemTaskParser` | 物品 ID | 数量 | NPC 交付；`Data3` 可限制 NPC ID |
| `KillMonster` | `UKillMonsterTaskParser` | 怪物 ID | 数量 | `Kill` |
| `Build` | `UBuildTaskParser` | 建筑/物品 ID | 数量 | `Building` |
| `Harvest` | `UHarvestTaskParser` | 收获物 ID | 数量 | `Harvest` |
| `Purify` | `UPurificationTaskParser` | 净化区域 ID | - | 世界净化提交 |
| `CompleteDailyCount` | `UCompleteDailyCountTaskParser` | 完成次数 | - | `DailyCompleted` |
| `ReachCurrency` | `UReachCurrencyTaskParser` | 首次达到的货币数量 | - | `Currency` |

数量任务优先使用 `TargetCount`；当 `TargetCount <= 0` 时，击杀、建造、收获和提交任务读取 `Data2`，完成每日次数和货币目标读取 `Data1`。

## 4. 客户端接口

从本地玩家的 `ARobotPlayerState` 获取对应 `UBaseTaskComponent` 后使用：

```cpp
TArray<UBaseTaskParser*> DailyParsers = TaskComponent->Client_GetTasksByType(TEXT("Harvest"));
TArray<UBaseTaskParser*> SubmitParsers =
    TaskComponent->Client_GetTasksByParserClass(USubmitItemTaskParser::StaticClass());
```

解析器提供：

```cpp
Parser->GetTaskId();
Parser->GetTaskName();
Parser->GetTaskDesc();
Parser->GetState();
Parser->GetProgress();
Parser->GetTotal();
Parser->GetData1();
Parser->GetData2();
Parser->GetData3();
```

客户端只发送意图，不直接写进度：

```cpp
TaskComponent->Req_InteractTaskNPC(NPCActor);          // 创建该 NPC 当日可提供任务，并触发 TalkNPC
TaskComponent->Req_AcceptTask(TaskId);                 // 接取 UnTaken 任务
TaskComponent->Req_CompleteTask(NPCActor, TaskId);     // 交付材料；若已 PreCompleted 则完成/领奖
TaskComponent->Req_ClaimTaskReward(NPCActor, TaskId);  // 在合法 NPC 处领取奖励
TaskComponent->Req_SubmitPurification(PurificationActor); // 提交世界净化材料
```

服务端会重新校验玩家、NPC、距离、任务状态、物品数量和重复请求。`Req_SetProgress` 仅保留兼容性，服务器拒绝客户端直接推进任务。

## 5. 服务器玩法事件接入

玩法系统在服务器成功完成并持久化自身行为后，调用：

```cpp
UTaskSubsystem* Tasks = GameInstance->GetSubsystem<UTaskSubsystem>();
Tasks->Server_NotifyGameplayEvent(UserId, EventType, TargetId, Delta);
```

事件名使用 `RobotTaskEvents` 命名空间中的稳定常量。已有接线：

- 怪物死亡：`EventType = "Kill"`，`TargetId` 必须为配置中的稳定 `MonsterId`，不能使用奖励 ID 或运行时类名
- 收获完成：`EventType = "Harvest"`
- 建造完成：`EventType = "Building"`
- 任务 NPC：`EventType = "TalkNPC"`
- 货币存档成功：`EventType = "Currency"`，`TargetId` 为当前货币数量
- 任务完成：内部发送 `TaskCompleted`；每日任务额外发送 `DailyCompleted`
- 世界净化提交成功：`EventType = "Purify"`，`TargetId` 为稳定的净化区域 ID

新增玩法只需在服务器成功点发事件，不要从客户端调用 `Server_AddProgress`。

## 6. NPC 接入

任务 NPC Actor 可挂 `UTaskNPCInteractionComponent`：

```cpp
UTaskNPCInteractionComponent* TaskNPC =
    NPCActor->FindComponentByClass<UTaskNPCInteractionComponent>();
```

- `NPCId`：对话条件、交付限制使用的稳定 ID。
- `NPCGroupId`：每日/主线任务提供者分组；只参与创建任务，普通彩蛋对话 NPC 可以不设置分组。
- `MaxAccessDistance`：服务器 RPC 的最大合法交互距离。

交互输入由客户端调用自己任务组件上的 `Req_InteractTaskNPC(NPCActor)`；不要直接调用 NPC 组件修改玩家任务。

## 7. 净化任务事务

`FPurificationTaskConfig` 将 `PurificationId` 映射到 `TaskId` 和 `RequiredItems`。服务器处理顺序如下：

1. 检查世界任务是否已完成或正在提交。
2. 用背包批量事务扣除所有材料。
3. 把完成状态写入 `UTaskSaveGame::WorldTaskProgress`。
4. 世界存档成功后发送 `Purify` 事件并同步所有在线玩家；有奖励任务镜像为 `PreCompleted`，无奖励任务镜像为 `Completed`。
5. 世界存档失败时回滚背包和内存中的世界任务状态。

同一净化区域在进程内有并发锁，避免多个玩家同时提交导致重复扣料。Dedicated Server 必须已有稳定 `WorldSaveId`，否则世界存档接口会拒绝净化提交，避免串档。

净化 Actor 挂载 `UPurificationInteractionComponent`，设置稳定的 `PurificationId` 和交互距离。客户端把该 Actor 传给 `Req_SubmitPurification`；服务器从组件读取 ID，不接受客户端直接提交任意 ID。

## 8. 奖励和存档一致性

奖励字符串由 `UCoreExtendUtil::ParseIdCountFromString` 解析。物品奖励通过背包批量事务发放：

- 背包保存失败：任务保持 `PreCompleted`。
- 背包保存成功但任务保存失败：保留事务回执，重试同一领奖不会重复发奖。
- 任务保存成功：清理事务回执，并在此后广播任务完成、解锁主线和推进成就。

玩家主动领奖后，无法解析为物品列表的非空奖励字符串才会转交 `Server_TryGrantTaskReward`。项目可在任务组件子类中覆写该接口实现自定义奖励；基类默认拒绝，避免把未知奖励误判为已发放。任何玩法事件和任务进度更新都不会调用该接口。

玩家任务以玩家 ID 保存；净化任务以世界命名空间保存。任务进度复制使用 `COND_OwnerOnly`，客户端只能看到自己的玩家任务和同步到自己的世界任务镜像。

## 9. C++ 验证

命令行自动化测试前缀为 `Robot.Cpp`，覆盖：

- 基础、背包、建筑、宝箱和任务存档校验。
- 世界任务 Map Key 与 `TaskId` 一致性。
- 十种内置 TaskType 的非空和唯一性契约。
- 十种内置任务类型与 `Kill/Building/Harvest/TalkNPC/Purify/DailyCompleted/TaskCompleted/Currency` 的触发匹配契约。
- `UBaseTaskComponent` 可作为原生默认组件；配置未指定蓝图子类时仍能初始化任务运行时。

