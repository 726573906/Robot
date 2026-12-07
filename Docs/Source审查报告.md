# Robot 项目 Source 代码审查报告

> 状态说明（2026-11-06）：本文前半部分是修改前的基线审查，行号和“未修复”描述不再全部代表当前代码。当前有效结论以本文末尾“2026-11-06 最新复审”和项目根目录 `代码重构记录.md` 为准。

## 1. 审查范围与结论

- 审查目录：`Source/`
- 文件规模：约 206 个源码/配置/资源文件
- 主要模块：存档、联机登录、玩家、物品、建筑、UGC 流送、GAS 能力系统、任务、采集、商店、宝箱、地图和时间系统
- 审查方式：只读检查源码、构建配置、现有日志和关键调用链；未修改源代码，未执行会生成新的 `Intermediate/Binaries` 的编译操作

总体判断：项目目前处于功能原型和系统搭建阶段。模块覆盖面较广，但编译基线、服务器权威、安全校验、存档一致性和建筑系统仍未闭环。当前不建议继续大规模增加新功能，应先修复阻断问题并建立 Dedicated Server 双客户端测试基线。

---

## 2. P0：优先阻断问题

### 2.1 Game/Shipping 构建风险

1. Runtime 模块无条件依赖编辑器模块 `UnrealEd`、`BlueprintGraph`、`KismetCompiler`、`EditorSubsystem`、`AssetTools` 等。
   - 位置：`Source/Robot/Robot.Build.cs:75-81`
   - 影响：Game、Dedicated Server 或 Shipping 目标可能出现 UBT 模块依赖错误，或把编辑器代码带入运行时。

2. `ReEnvEditorLibrary` 直接使用编辑器 API，未使用 `WITH_EDITOR` 隔离，也没有拆分到编辑器模块。
   - 位置：`Source/Robot/Utility/ReEnvEditorLibrary.cpp:5-13`
   - 影响：非 Editor 目标可能无法编译或链接。

3. Shipping/非 Windows 分支引用未定义变量 `SavedDir`。
   - 位置：
     - `Source/Robot/Utility/FileUtils.cpp:84-90`
     - `Source/Robot/Core/SaveGame/SaveGameSetting.cpp:48-54`
   - 影响：当前非 Shipping Windows 开发分支可能暂时避开，但 Shipping 或非 Windows 构建存在明确编译风险。

4. 存在可疑或不规范的 UHT 标记。
   - `UFUNCTION(Blueprintable)`：`Source/Robot/Utility/FileUtils.h:35`
   - `UPROPERTY(Blueprintable, BlueprintReadOnly)`：`Source/Robot/Modules/Buildings/Data/BuildingItem.h:47`
   - 重复 `BlueprintReadWrite`：`Source/Robot/Modules/Login/Data/RoomInfo.h:17`
   - 建议在重新生成工程后用 Editor/Game/Server 三种目标分别跑 UHT。

5. 现有日志显示模块与当前引擎 BuildId 不兼容。
   - 位置：`Saved/Logs/Robot.log:362-382`
   - 日志包含 `Robot`、`FlexPartition`、`CommonUser`、`AsyncLoadingScreen` 等模块被标记为 incompatible 或 missing。
   - 还存在旧项目路径和旧构建产物痕迹，说明工程可能经历过引擎升级、复制或目录迁移。

### 2.2 服务器 RPC 与数据安全

1. 客户端可通过 `Server_AddItem` 传入任意物品 ID、数量、价值、槽位和用户 ID。
   - 位置：
     - `Source/Robot/Modules/Items/InventoryComponent.h:60-65`
     - `Source/Robot/Modules/Items/InventoryComponent.cpp:112-129`
   - 影响：存在刷物品、刷价值、修改他人存档的风险。

2. 采集校验固定返回 `true`，距离、目标合法性、采集状态均未校验。
   - 位置：`Source/Robot/Modules/Harvest/HarvestActorComponent.cpp:18-23`

3. 商店购买校验固定返回 `true`，没有扣除货币、检查库存和购买数量。
   - 位置：`Source/Robot/Modules/ShopNPC/ShopActorComponent.cpp:53-58`

4. 多个 RPC 信任客户端提交的 `FUniqueNetIdRepl`。
   - 涉及：玩家开始/退出、死亡、采集、商店、建筑和物品操作。
   - 正确做法：服务器从 RPC 所属的 `PlayerController`、`PlayerState` 或连接对象取得真实玩家身份，不应接受客户端提供的身份参数。

5. 多处直接调用 `Client_xxx_Implementation()`，不会发送客户端 RPC。
   - 位置示例：
     - `Source/Robot/Modules/Buildings/BuildingComponent.cpp:95`
     - `Source/Robot/Modules/Buildings/BuildingComponent.cpp:114`
     - `Source/Robot/Modules/Harvest/HarvestActorComponent.cpp:35`
     - `Source/Robot/Modules/ShopNPC/ShopActorComponent.cpp:86`
   - 影响：服务器本地执行了回调，但拥有客户端可能收不到完成事件。
   - 应调用 RPC 包装函数 `Client_xxx(...)`，而不是直接调用 `_Implementation`。

### 2.3 存档系统

1. 读取云文件却绑定写入完成委托。
   - 位置：`Source/Robot/Core/SaveGame/SaveGameSubsystem.cpp:29-36`
   - 当前使用 `AddOnWriteUserFileCompleteDelegate_Handle`，读取流程应使用对应的 Read 委托。
   - 影响：正常读取完成后可能不触发加载回调。

2. 异步 Handler 只以 `SlotName` 为键，没有包含用户 ID。
   - 位置：`Source/Robot/Core/SaveGame/SaveGameSubsystem.cpp:22-24`
   - 影响：多个玩家同时加载同类存档时会互相覆盖或丢失回调。

3. 云读失败、云文件解析失败或 `GetFileContents` 失败时，业务回调可能永远不触发。
   - 位置：`Source/Robot/Core/SaveGame/SaveGameSubsystem.cpp:48-116`

4. 本地存档路径没有包含用户 ID。
   - 位置：`Source/Robot/Core/SaveGame/SaveGameSubsystem.cpp:118-120`
   - 影响：本地多人或测试用户可能共用同一个存档文件。

5. 云保存调用后立即回调成功，没有等待真实的异步写入结果。
   - 位置：`Source/Robot/Core/SaveGame/SaveGameSubsystem.cpp:142-153`
   - 影响：写入失败仍会被上层当成成功处理。

6. 读取和保存使用 OnlineSubsystem 的方式不一致：读取使用默认子系统，保存使用配置的 `CloudName`。
   - 位置：`Source/Robot/Core/SaveGame/SaveGameSubsystem.cpp:25`、`128-140`

7. 多处直接解引用 OnlineSubsystem、IdentityInterface 和用户 ID。
   - 位置：`Source/Robot/Core/SaveGame/SaveGameSubsystem.cpp:53`、`174-176`
   - 影响：离线、未登录或 OSS 初始化失败时可能崩溃。

### 2.4 建筑系统基本不可用

1. `SpawnBuilding` 条件写反。
   - 位置：`Source/Robot/Modules/Buildings/BuildingManagerSubsystem.cpp:144-185`
   - 当前只有 `Item == nullptr` 时进入逻辑，之后又访问 `Item->GetActorPath()`；有效 Item 反而不会生成。

2. `SpawnBuilding` 的异步 lambda 捕获局部变量 `Flag` 的引用。
   - 位置：`Source/Robot/Modules/Buildings/BuildingManagerSubsystem.cpp:146-183`
   - 影响：异步回调执行时局部变量已离开作用域，构成悬空引用和潜在崩溃。

3. `UBuildingItem::Guid` 没有生成，父子关系字段也没有真正初始化。
   - 位置：`Source/Robot/Modules/Buildings/Data/BuildingItem.h:21-50`
   - `SetData()` 只设置了字符串、配置、Transform 和时间，没有设置 `Guid`、`bChild`、`ParentStreamingID`、`ChildrenGuids`。
   - 影响：UGC 流送注册可能全部使用无效 GUID，并产生覆盖和关联失败。

4. 加载存档建筑时丢失持久化身份和状态。
   - 位置：`Source/Robot/Modules/Buildings/BuildingManagerSubsystem.cpp:250-259`
   - `InitBuildings()` 重新生成 UniqueId，忽略保存的 UniqueId、ParentUniqueId、StartTime 和 State。

5. 根建筑从 `BuildingMap` 移除时没有同步销毁流送 Actor 和注册信息。
   - 位置：`Source/Robot/Modules/Buildings/BuildingManagerSubsystem.cpp:74-100`

6. 拆除检查逻辑疑似反向。
   - 位置：`Source/Robot/Modules/Buildings/BuildingComponent.cpp:66-75`
   - 当背包有空间接收返还物品时，当前代码返回 `false`；背包没有空间时反而可能继续拆除。

7. `ServiceTime` 没有推进。
   - 位置：`Source/Robot/Modules/Buildings/BuildingManagerSubsystem.h:52-53`
   - 影响：建筑建造进度和完成状态可能长期停留在初始时间。

---

## 3. P1：核心功能问题

### 3.1 物品与背包

1. `InventorySize` 默认值为 0，没有发现初始化或配置入口。
   - 位置：`Source/Robot/Modules/Items/InventoryComponent.h:45-46`
   - 影响：槽位检查基本都会失败。

2. 自动叠加已有物品时，输出槽位被设置为输入参数 `Slot`，默认是 `-1`，而不是实际已有槽位。
   - 位置：`Source/Robot/Modules/Items/InventoryComponent.cpp:67-83`

3. 负数数量没有统一拒绝。
   - `Server_AddItem` 传入负数可变成移除；`Server_RemoveItem` 传入负数可变成增加。
   - 位置：`Source/Robot/Modules/Items/InventoryComponent.cpp:112-129`

4. 客户端物品缓存不会正确删除空槽，也不会在槽位物品 ID 变化时更新 ItemId。
   - 位置：`Source/Robot/Modules/Items/InventoryComponent.cpp:152-165`

5. `GetCount(ItemId)` 只返回第一个匹配物品的数量，无法正确处理同一物品分布在多个槽位的情况。
   - 位置：`Source/Robot/Modules/Items/Data/ItemDatas.h:129-139`

6. 读取物品配置时把 ItemId 传给了类型表查询，应该使用 `ItemConfig.Type`。
   - 位置：`Source/Robot/Modules/Items/Data/ItemConfigDataAsset.h:98-101`

### 3.2 GAS、属性和死亡

1. Character 和 PlayerState 各自存在 AbilitySystemComponent 设计，但两者没有明确的 Owner/Avatar 统一策略。
   - 位置：
     - `Source/Robot/Core/Character/RobotCharacter.h:119-121`
     - `Source/Robot/Core/Player/RobotPlayerState.cpp:20-22`

2. ASC 的 `DeathState` 声明为复制，但 `GetLifetimeReplicatedProps()` 没有注册它。
   - 位置：`Source/Robot/Core/Character/AbilitySystem/RobotAbilitySystemComponent.h:89-92`、`RobotAbilitySystemComponent.cpp:27-31`

3. HealthComponent 的死亡状态赋值和状态转换逻辑被注释，`OnRep_DeathState` 会先恢复旧值，导致客户端状态无法稳定推进。
   - 位置：`Source/Robot/Core/Character/Components/RobotHealthComponent.cpp:63-105`、`107-149`

4. `Server_SetTotalEnergyCapacity_Implementation()` 直接调用 `Client_SetCurrentXAttr_Implementation()`，能量变化不会通过客户端 RPC 发送。
   - 位置：`Source/Robot/Core/Character/AbilitySystem/RobotAbilitySystemComponent.cpp:302-306`

5. 服务器核心耐久扣减仍是 TODO，当前只打印/转发，没有实际数据修改。
   - 位置：`Source/Robot/Core/Character/AbilitySystem/RobotAbilitySystemComponent.cpp:252-260`

6. 温度相关抗性和伤害倍率全部固定返回 1。
   - 位置：`Source/Robot/Core/Character/AbilitySystem/RobotAbilitySystemComponent.cpp:320-333`

### 3.3 地图、数据资产和流送

1. 地图完成检查使用全局 `GWorld`，没有超时和明确失败状态。
   - 位置：`Source/Robot/Core/Map/MapManagerSubsystem.cpp:46-73`
   - 影响：加载失败时可能无限递归/逐帧轮询。

2. 地图卸载后仍可能进入等待“已加载完成”的流程。
   - 位置：`Source/Robot/Core/Player/RobotPlayerController.cpp:55-79`

3. DataAsset 已经初始化完成后再次调用 `Init()` 不会广播 `DataAssetLoaded`，后加入的对象可能错过初始化事件。
   - 位置：`Source/Robot/Core/DataAsset/DataAssetSubsystem.cpp:19-26`、`49-67`

4. UGC 网格 2D/3D 判断写反。
   - 位置：`Source/Robot/Modules/Buildings/UGCPartition/UGCPartitionHashGrid.h:93`

5. `UpdatePlayerSources()` 遇到任意一个 PlayerController 没有 Pawn 就直接 `return`，会忽略其余玩家。
   - 位置：`Source/Robot/Modules/Buildings/UGCPartition/UGCPartitionSystem.cpp:256-260`

6. `UUGCPartitionSystem::Deinitialize()` 无条件访问 `UGCPartitionHandle`。
   - 位置：`Source/Robot/Modules/Buildings/UGCPartition/UGCPartitionSystem.cpp:169-182`
   - 影响：初始化不完整或销毁顺序变化时可能崩溃。

### 3.4 房间、掉落和对象生命周期

1. 房间删除把 `RoomId` 当作数组下标，房间删除和重排后 ID 会失配。
   - 位置：`Source/Robot/Modules/Login/SessionSubsystem.cpp:80-84`

2. 掉落/储物箱 ID 恢复逻辑存在重复 ID 风险。
   - 位置：`Source/Robot/Modules/PlayerState/PlayerStateSubsystem.cpp:68-75`、`122-125`
   - 恢复最大 ID 后没有加 1，下一次分配可能重复。

3. 生成 Storage Actor 后没有判断 `SpawnActor()` 返回值就解引用。
   - 位置：`Source/Robot/Modules/PlayerState/PlayerStateSubsystem.cpp:103-110`

4. 多个异步回调捕获裸 `this`，没有使用弱对象或取消句柄。
   - 涉及：数据资产、建筑、储物箱、异步文件加载等。
   - 影响：地图切换、游戏退出或子系统销毁期间可能回调到无效对象。

5. `FBuildingGroup::BuildingItem` 使用未初始化的裸指针。
   - 位置：`Source/Robot/Modules/Buildings/Data/BuildingGroup.h:17-20`
   - 现有日志已经记录：`ObjectProperty FBuildingGroup::BuildingItem is not initialized properly`。

---

## 4. 已完成度不足的模块

- 宝箱开启、添加、移除交互主体基本被整体注释：`Source/Robot/Modules/Chest/TreasureChestComponent.cpp:69-148`
- 机械核心初始化仍是 TODO：`Source/Robot/Modules/MechanicalCore/MechanicalCoreSubsystem.cpp:26-31`
- 任务组件 `Register()` 为空：`Source/Robot/Modules/Task/BaseTaskComponent.cpp:51-53`
- Loading Screen 的实际显示/隐藏逻辑大部分被注释：`Source/Robot/Core/Map/MapManagerSubsystem.cpp:161-221`
- PlayerController 的锁定/解锁角色函数为空：`Source/Robot/Core/Player/RobotPlayerController.cpp:13-20`
- 温度系统启动 Tick 仍标记为测试代码：`Source/Robot/Modules/WeatherTime/TimeSubsystem.cpp:6-10`
- C++ 源码中没有发现针对 Robot 业务模块的自动化测试。

现有日志还显示 Blueprint 资产存在编译错误，例如 `WBP_Harvest` 引用了不存在的 `InventoryComponent.GetItems`，以及自动化建筑工具引用了已不存在的节点/函数。相关记录见 `Saved/Logs/Robot-backup-2026.08.05-05.22.11.log` 和同目录其他 Robot 日志。

---

## 5. 建议的后续工作顺序

### 阶段一：建立可编译基线

1. 对齐引擎、插件和项目目录，清理过期模块/BuildId 产物。
2. 将编辑器工具拆分到 `RobotEditor` 模块，或用 `WITH_EDITOR` 正确隔离。
3. 修复 `SavedDir`、UHT 标记和所有 Editor/Game/Server 构建错误。
4. 分别验证：Editor、Game、Dedicated Server、Shipping。

### 阶段二：建立服务器权威模型

1. RPC 不再接受客户端传入 UserId。
2. 服务器从连接对应的 PlayerController/PlayerState 获取身份。
3. 统一处理数量、槽位、物品 ID、距离、目标、库存、货币和建筑位置验证。
4. 拒绝负数、溢出、非法槽位、未知配置和超范围 Transform。
5. 修复所有直接调用 `_Implementation()` 的客户端 RPC。

### 阶段三：重构存档系统

1. 使用正确的 Read/Write 云文件委托。
2. 用 `(UserId, SlotName)` 作为唯一异步请求键。
3. 为成功、失败、超时、取消、解析失败建立统一回调协议。
4. 本地路径加入用户标识，并确保目录创建和原子写入。
5. 统一读取和保存使用的 OnlineSubsystem。
6. 增加掉线、重连、并发读取、写入失败和旧版本存档迁移测试。

### 阶段四：修复物品与建筑闭环

1. 先修复背包容量、槽位、叠加、删除和客户端缓存。
2. 为建筑建立稳定的 UniqueId/FGuid、父子关系和加载恢复规则。
3. 修复创建、预览、流送、销毁、拆除返还和存档一致性。
4. 接入真实服务器时间，保证建筑进度可以推进。
5. 完成采集、商店、宝箱与背包/货币/存档的事务流程。

### 阶段五：统一 GAS 与死亡系统

1. 明确 ASC 放在 PlayerState 还是 Character，并固定 Owner/Avatar 生命周期。
2. 完成属性初始化和复制，避免客户端只维护本地临时 Map。
3. 完成冷却、能量、温度、核心耐久、死亡、复活和掉落的服务端状态机。
4. 删除 HealthComponent 和 ASC 之间重复且不一致的死亡状态来源。

### 阶段六：补齐自动化验证

至少覆盖以下场景：

- 双客户端尝试刷物品、负数数量和伪造 UserId
- 多用户并发读取/保存同一类型存档
- 掉线、重连和存档写入失败
- 建筑创建、预览、拆除、父子建筑和重载恢复
- 地图加载成功、加载失败、卸载和超时
- 玩家死亡、掉落生成、拾取和重启恢复
- Dedicated Server 与监听服务器行为差异

## 6. 建议的验收门槛

在继续扩展玩法前，建议至少满足：

1. Editor、Game、Dedicated Server、Shipping 均能成功编译。
2. 服务器端不再信任客户端 UserId 和经济数据。
3. 存档读写在成功和失败路径都能结束回调。
4. 背包和建筑在重启后数据一致。
5. 双客户端 PIE 测试中不存在可复现的刷物品、串档和建筑重复生成问题。

---

## 7. 2026-11-06 最新复审

### 7.1 已关闭的高风险问题

- CommonGame 已在项目中禁用，项目源码不再依赖 CommonGame；`/Script/CommonUI.CommonGameViewportClient` 属于 CommonUI 类，不是 CommonGame 插件依赖。
- Editor 模块依赖已按 `Target.bBuildEditor` 隔离，并新增项目侧 Dedicated Server Target。
- 登录、踢人、采集、商店、建筑和背包的主要入口已改为服务端身份与服务端配置校验。
- 玩家加载/保存采用参与者屏障和超时状态机；本轮补齐了无平台账号的单机本地身份生命周期。
- 本地/云存档的回调、用户隔离、版本封装、CRC、主备份回退、修订冲突、写入队列和本地原子替换已实现。
- 背包槽位、叠加、负数、未知配置、存档异常条目和 `int64` 溢出已增加服务器防护。
- 建筑持久化、死亡掉落两阶段事务、房间在线搜索包装、地图加载超时、任务客户端初始化和宝箱存档参与者已接入。

### 7.2 P1：功能闭环仍不完整

1. **宝箱/死亡掉落取物闭环**
   - 死亡掉落现已允许所有已就绪玩家拾取，不再做掉落所有者校验；已补服务器距离、状态、背包空间、并发锁、跨玩家幂等 TransferId、空容器销毁和存档条目删除。
   - 随机宝箱的服务端距离校验、按宝箱互斥、跨存档物品转移、空箱删除和重启恢复已补齐；不依赖旧的客户端 Open/Add/Remove 代码。
   - UI 打开/完成回调按要求未处理；未来钥匙条件已预留 `Server_CheckOpenRequirements`，钥匙消耗仍需纳入事务后实现。

2. **商店持久化和限购模型**
   - `UShopSaveGame` 已保存玩家限购库存并记录 UTC 刷新日，购买成功后立即写回存档。
   - 仍没有失败原因枚举；需要在蓝图/资产侧确认 `UShopActorComponent` 实际挂载在玩家 `PlayerState`，否则其服务端身份获取会失败。本轮不处理 UI。

3. **任务系统**
   - 已有配置注册、客户端 Parser、复制进度、服务器任务存档和 `Service_SetProgress` 权威入口。
   - 仍缺少击杀/采集/建筑等事件监听、进度上限/完成条件、领奖幂等和奖励发放事务。

4. **机械核心、温度与死亡**
   - `UMechanicalCoreSaveGame` 已保存核心配置 ID、当前耐久，ASC 核心伤害会扣减并持久化。
   - 三项温度系数仍固定返回 1，需要正式的温度曲线/配置表后实现。
   - ASC 已统一为 PlayerState 所有、Character Avatar；`URobotHealthComponent` 的死亡事件桥接和复活表现仍需继续联调。

5. **服务器列表与加入流程**
   - 已能把 CommonSession 搜索结果转换成项目 `FRoomInfo` 并用原始结果加入。
   - 后端已补搜索超时、私有房间过滤和 late callback 防护；仍缺少版本/地图/人数筛选、加入失败细分和 UI 状态机。本轮按要求不处理 UI。

6. **地图切换**
   - 加载轮询已有 60 秒超时；`Server_LockHero` / `Server_UnlockHero` 已补移动和视角输入锁定。
   - 地图卸载已补有界重试、阻塞回收、安全移除和失败后延迟恢复；同一 MapId 仍有玩家时不会卸载，其他副本玩家不再错误阻塞当前副本。

### 7.3 P1：存档仍需加强的边界

- 建筑、背包、掉落、宝箱等分散在不同文件，当前靠保存顺序和事务标记降低风险，不是严格的跨文件原子提交。
- 云接口没有条件写/CAS 时，两台设备从同一修订同时修改仍可能发生最后写覆盖；真正解决需要平台条件写或账号级服务端锁。
- 存档结构虽有 `SchemaVersion`，尚未建立逐版本迁移函数和迁移自动化测试。
- 本轮已在背包加载时拒绝异常条目；建筑、任务、宝箱、商店数据还需要同级别的字段范围、配置存在性和引用完整性校验。

### 7.4 P2：工程和验证缺口

- 蓝图节点和界面联调暂按用户要求延期；历史日志中的 `WBP_Harvest` 等资产问题不在本轮处理范围。
- 需要完整验证 Editor、Game、Dedicated Server、Shipping。当前项目 C++ 单元和 UHT 已通过阶段性验证，但标准 UBT 会因引擎目录时间戳写权限停止，未修改引擎绕过。
- 需要双客户端 PIE、监听服务器和 Dedicated Server 的端到端测试，至少覆盖登录、搜索/创建/加入、踢人、断线保存、死亡拾取、建筑恢复和云冲突。
- 项目没有覆盖业务系统的自动化测试；优先补充存档解析/迁移、背包边界、任务领奖幂等和容器并发测试。

### 7.5 本轮新增修正验证

- 单机本地身份、库存存档清洗、库存溢出防护、继承复制条件修正均只修改 `D:/A_UE/Game/AIGame/Robot` 下的项目文件。
- 使用项目现有响应文件重新编译 `Module.Robot.6.cpp`，MSVC 退出码为 0。
- 死亡掉落拾取入口允许所有已就绪玩家操作，不做拾取者与掉落生成者的所有权比较；`OwnerUserId` 仅用于定位掉落存档。
- UHT 处理 `RobotEditor` 成功；本轮未处理 UI、Widget、Loading Screen 或蓝图界面联调。
- 未修改引擎源码、引擎配置或任何插件内容；`E:/wallan2023/cat/catworld2` 未创建、未修改任何文件。

## 8. 2026-11-06 世界共享容器复审结论

### 已关闭

- 世界宝箱和个人建造箱均按世界共同持有处理，所有已就绪玩家有访问权限，不存在创建者/所有者授权分支。
- 宝箱使用独立世界存档槽、稳定 UniqueId、耗尽墓碑、服务端距离与背包校验、每箱事务锁和 TransferId 幂等恢复。
- 建造箱/死亡掉落事务改为按容器 ID 独立锁，不同容器可并行；最终来源保存失败会恢复原始容器数据。
- 动能/电磁伤害重复扣减已修复，死亡检查改为目标 ASC。
- 死亡边界已确认：能源、核心、结构任意一项小于等于 0 即死亡；死亡表现 Ability 失败不会阻止权威死亡状态和掉落流程。

### 仍未完成或需要玩法规则

- 宝箱钥匙目前只有条件检查扩展点，没有定义钥匙配置、是否消耗、消耗数量及失败原因展示；消耗型钥匙必须和宝箱/背包存档组成同一事务。
- 宝箱随机稀有度仍固定为 5，需要世界难度、区域等级或玩家等级的正式规则。
- 世界容器存档尚未建立 SchemaVersion 的逐版本迁移器和异常数据清洗规则。
- 未执行双客户端 PIE/Dedicated Server 运行测试；编译通过不能替代并发、断线和崩溃恢复测试。

### 本轮验证状态

- UHT 成功且无反射错误。
- `Module.Robot.2.cpp`、`Module.Robot.5.cpp`、`Module.Robot.6.cpp` 编译成功。
- 完整 UBT 因禁止写入引擎 Timestamp 而终止，没有为通过构建而修改引擎或插件。

## 9. 2026-11-13 最新复审结论

### 本轮已关闭

- 业务组件对 `URPCActorComponent` 的继承已清零；通用玩家、背包和身份操作已转移到静态工具方法。
- RPC 和对外请求入口的方向命名已统一：`Server_` 表示服务端权威方法，`Client_` 表示服务端通知客户端，`Req_` 表示客户端请求服务端。项目配置不再依赖旧函数名重定向。
- 玩家唯一 ID 已由“只比较 ID 原文”改为“身份来源 + ID”的规范键，同时兼容旧纯 ID 数据。
- 存档 ID 已统一为 `FRobotSaveId(Scope, OwnerKey, SlotName)`，玩家路径使用身份键哈希，世界存档使用锁定的稳定命名空间。
- Dedicated Server 不再在缺少世界 ID 时把多个世界写入 `World_Unscoped`，并支持 `-ServerSaveDir` 对接持久化目录。

### 仍需运行环境验收

- 用真实 Steam/EOS/离线账号各跑一次旧存档读取和新路径迁移，确认平台身份类型与现网数据一致。
- 用两个不同 `WorldSaveId` 的 Dedicated Server 共用同一 `ServerSaveDir` 进行重启、并发保存和隔离验证。
- 旧蓝图节点不会再通过配置重定向自动迁移；按当前范围只保证 C++ 调用点使用正式接口名，不处理蓝图资产。

### 编译状态

- `RobotEditor Win64 Development` 最终 UHT、C++ 和 DLL 链接全部成功。
- `RobotServer` UHT 成功，且专服差异最大的存档、会话和文件工具实现通过 Server 目标单文件编译；本轮未完成首次全量 Server 链接。

