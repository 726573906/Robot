# Robot C++ 功能—蓝图闭环缺失清单

> 范围：仅对 `Source/Robot` 的 C++ 蓝图契约与 `Content` 中可识别的蓝图/数据资产名称做静态对照；不读取蓝图节点、配置值、关卡摆放和运行时结果。因此“未发现”表示未能从当前资产命名/引用证据确认，不等同于绝对不存在。

## 总结

- C++ Editor/Server 目标均可编译。
- Content 中能直接识别到的项目蓝图/数据资产主要集中在：登录、主界面、玩家、物品、采集、建筑、商店、任务、地图和加载界面。
- 多数核心系统的 C++ 接口存在，但没有同名或可识别的蓝图资产证据；这些系统需要补齐蓝图派生类、组件挂载、DataAsset/DataTable、UI 绑定和事件驱动。
- 怪物 StateTree 条件存在 C++ 侧故障默认通过风险，见文末“优先问题”。

## 功能清单

| 功能名称 | 蓝图配置（当前可识别资产） | 蓝图实现（当前可识别资产） | 蓝图调用接口（C++ 暴露） | 蓝图缺失/待确认 |
|---|---|---|---|---|
| 游戏启动与模式 | `BP_RobotGameMode`、`BP_RobotEmptyGameMode`、`DA_RobotModuleConfigRegistryDataAsset`、`DA_RobotModuleDataAsset` | GameMode/模块装配资产存在 | GameMode、GameInstance、模块注册/Subsystem 生命周期 | 需确认最终启动地图是否使用正确 GameMode，以及模块注册资产是否完整 |
| 登录、服务器列表、进入游戏 | `WBP_Login`、`WBP_ServerList`、`WBP_ServerView`、`WBP_SessionView`、`WBP_StarGame`、`OBP_SessionViewData` | 登录/会话 UI 资产存在 | `UServerSubsystem`、`UWorldSessionSubsystem`、`RobotPlayerController` 的登录/加入/创角接口 | 需确认按钮事件、异步回调、失败提示、创角后自动续接加入是否已连线 |
| 玩家角色与输入 | `BP_ThirdPersonCharacter`、`BP_BCC_01_BroBot`、`BP_RobotPlayerController`、`DA_PlayerComponent` | 角色、Controller、AnimBP 资产存在 | `ARobotCharacter`、`ARobotPlayerController`、玩家组件初始化/交互接口 | 需确认最终角色是否继承 `ARobotCharacter`，输入映射和交互输入是否绑定 |
| 玩家属性/生命/死亡 | `DA_PlayerComponent` | 未发现专用玩家属性/生命蓝图资产 | `URobotHealthComponent`、AbilitySystem、玩家状态/死亡接口 | 需补/确认属性容器、生命组件、死亡/濒死/复活事件在角色蓝图中的组件与表现绑定 |
| 能力系统/技能/开火 | `BP_Bullet`、`NewAnimMontage1`；`UFireGameplayAbility` 仅为空派生类 | 未发现可识别的技能 Ability 蓝图集合 | `URobotGameplayAbility`、`URobotAbilitySystemComponent`、技能授予/激活接口 | 需确认技能类、GameplayEffect、投射物、输入标签和动画均已在蓝图/资产中配置；`FireGameplayAbility` 无独立 C++ 逻辑 |
| 物品与库存 | `BP_ItemModule`、`DA_Item`、`DT_ItemConfig`、`DT_ItemTypeConfig`、`DT_RareConfig` | 物品模块蓝图存在 | `UInventoryComponent`、`UInventorySubsystem`、Item 数据结构/服务端增删接口 | 需确认库存 UI、拖拽/使用/丢弃/堆叠调用链和 RPC 失败反馈 |
| 世界储物箱/死亡掉落 | `BP_StoreActor`、`BP_DeathActor`、`DA_Storage` | 储物箱/死亡掉落相关蓝图资产存在 | `UStorageActor`、`ADeathDropActor`、`UPlayerStateSubsystem` 转移接口 | 需确认交互组件挂载、打开/存入/取出/销毁 UI 和死亡掉落领取流程 |
| 建筑放置与建筑管理 | `DA_Building`、`DT_Building`、演示 `BP_BaseBuilding1/BP_Building1..3` | 建筑蓝图/演示自动化资产存在 | `ABaseBuilding`、`UBuildingComponent`、`UBuildingManagerSubsystem` | 需确认正式建筑蓝图是否继承各 C++ 建筑类、放置预览/确认/取消/完成事件是否连通 |
| 建筑子功能：制作/维修/核心/矿机/太阳能/复活/图鉴/天赋 | 仅发现通用建筑资产；未发现按 C++ 类命名的正式资产 | 未能确认对应派生蓝图 | `ACraftingBuilding`、`ACoreRepairBuilding`、`ACoreCraftingBuilding`、`AMiningBuilding`、`AReviveBuilding`、`ACodexBuilding`、`ATalentBuilding` 等 | 高风险缺口：需逐类建立蓝图派生体、网格/交互组件、UI、配方/费用/产出配置，并放入世界 |
| 采集 | `DA_HarvestDataAsset`、`DT_HarvestModule`、`WBP_Harvest` | 采集 UI/配置资产存在 | `UHarvestActorComponent`、`UHarvestResourceComponent`、`UHarvestSubsystem` | 需确认资源 Actor/组件挂载、进度更新、取消/完成、奖励发放和 UI 回调 |
| 制作系统 | 未发现可识别 `CraftingConfigDataAsset`/配方蓝图资产 | 未发现专用制作工作台蓝图 | `UCraftingComponent`、`UCraftingSubsystem`、制作建筑接口 | 高风险缺口：需补配方 DataAsset/DataTable、工作台蓝图、开始/完成/取消 UI 和结果回调 |
| 任务系统 | `DA_Task`、`DT_TaskComponentConfig`、`DT_TaskParserConfig` | 未发现任务 UI/任务 NPC 蓝图 | `UTaskSubsystem`、`UBaseTaskComponent`、任务解析器类、任务交互组件 | 需确认任务接取/提交 UI、NPC 交互绑定、各解析器类型映射和进度事件 |
| 对话 | 未发现可识别 `DialogueAsset` 或对话 UI 资产 | 未发现专用对话 Widget/演出蓝图 | `UDialogueSubsystem`、`UDialogueInteractionComponent`、动作执行/条件评估接口 | 高风险缺口：需补对话资产、对话 UI、NPC 交互、选项提交、完成/触发回调和媒体事件 |
| 怪物生成与 AI | 未发现可识别 `MonsterCharacter`/`MonsterSettings`/StateTree 资产 | 未发现正式怪物蓝图或 StateTree 资产证据 | `AMonsterCharacter`、`AMonsterAIController`、`UMonsterRuntimeComponent`、StateTree 条件/任务 | 高风险缺口：需补怪物角色蓝图、AIController、StateTree、动画/攻击蒙太奇、生成点和奖励配置 |
| 商店/NPC/货币/银行 | `DA_Shop`、`DT_NPCConfig`、`DT_ShopConfig` | 商店配置资产存在，未确认 NPC 蓝图 | `UShopSubsystem`、`UShopActorComponent`、`UNPCWorldSubsystem`、`UCurrencySubsystem`、银行组件 | 需确认 NPC/商店 Actor 蓝图、购买/出售 UI、余额刷新、交易结果和事务失败反馈 |
| 机械核心 | 未发现可识别 `MechanicalCoreConfigDataAsset` 资产 | 未发现机械核心装备/展示蓝图 | `UMechanicalCoreSubsystem`、`UMechanicalCoreAttributeContainer`、能力授予接口 | 高风险缺口：需补核心配置、装备槽 UI、属性/技能映射、耐久/维修和存档恢复绑定 |
| 天赋树 | 未发现可识别 `TalentTreeConfigDataAsset` 资产 | 未发现天赋树 Widget/节点蓝图 | `UTalentTreeSubsystem`、`UTalentTreeComponent`、属性构建/解锁接口 | 高风险缺口：需补树配置、节点 UI、解锁/重置/资源消耗和复制刷新 |
| 宝箱 | 未发现可识别宝箱蓝图 | 未发现 `TreasureChest` 专用蓝图 | `UTreasureChestComponent`、`UTreasureChestSubsystem` | 高风险缺口：需补宝箱 Actor、开箱条件、奖励展示、取物/存物 UI 和一次性状态反馈 |
| 天气/世界时间 | 未发现可识别时间/天气蓝图资产 | 未发现天气表现蓝图 | `UTimeSubsystem`、世界时间存档接口 | 需确认时间推进、昼夜/天气表现、暂停/切图恢复和 UI 时钟绑定 |
| 地图/世界/分区流送 | `DA_Map`、`DT_Map`、`Maps/NewMap`、`Maps/WorldMap` | 地图资产存在 | `UMapManagerSubsystem`、World/Session/Partition 接口 | 需确认地图切换 UI、出生点、分区加载、世界注册和玩家进出世界事件 |
| 音频 | `CB_Dialogue`、`SC_Dialogue` | 对话音频类资产存在 | `UAudioSubsystem`、`USoundSubsystem` | 需确认全局音频设置、事件触发、对话/战斗/交互音效绑定 |
| 小游戏 | 未发现可识别 `MiniGameConfigDataAsset` 或小游戏 Widget | 未发现小游戏蓝图 | `UMiniGameSubsystem`、`UMiniGameComponent` | 高风险缺口：需补小游戏配置、入口交互、UI、计分/成功失败回调和奖励闭环 |
| 加载界面 | `WBP_Loading`、Common/Async Loading Screen 插件资产接口 | 加载 Widget 资产存在 | Loading Screen/World Session 加载状态接口 | 需确认加载屏障与世界/存档/玩家 Ready 状态绑定，避免 UI 提前放行 |

## 蓝图侧优先补齐顺序

1. 正式角色、PlayerController、GameMode、输入和玩家组件装配。
2. 怪物角色 + AIController + StateTree + 动画/攻击资产。
3. 建筑派生蓝图及制作/维修/矿机/复活等工作台配置。
4. 制作、对话、任务、商店、宝箱、死亡掉落等交互 UI 与回调。
5. 机械核心、天赋树、技能 Ability/Effect/投射物映射。
6. 地图出生点、世界注册、流送、加载屏障和最终启动流程。

## C++ 侧已知优先问题

`Source/Robot/Modules/Monster/Conditions/MonsterStateTreeConditions.cpp` 中，`IsDead`、`SearchFinished`、`InvestigateTimeout` 在运行时组件为空时返回 `true`；这可能让 StateTree 在初始化异常时错误进入死亡/结束/超时分支。建议改为失败关闭（返回 `false`）或显式错误状态。

