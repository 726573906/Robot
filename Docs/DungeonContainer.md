# 副本容器物资点（C++）

## 功能概述

副本容器是 `UDungeonContainerComponent`，继承现有 `UTreasureChestComponent` 的服务器校验、共享复制、开启和取放物品事务。组件实例只需要配置唯一 `UniqueId`；容器模板、副本归属和刷新概率全部从 `UContainerConfigDataAsset` 的 DataTable 读取。

奖励不会在地图加载时随机。玩家第一次与容器交互时，服务器才执行本轮刷新判定；判定完成后，奖励和空奖励结果都会写入世界存档，本轮不会再次改变。

## C++ 类型

| 类型 | 作用 |
|---|---|
| `UDungeonContainerComponent` | 副本容器物资点组件；只配置 `UniqueId` |
| `UDungeonContainerSubsystem` | 副本容器刷新、世界存档和首次交互奖励生成 |
| `ADungeonContainerRefreshBox` | 玩家进入后触发指定副本刷新状态的碰撞盒 |
| `UContainerConfigDataAsset` | 容器模板、副本、副本容器和触发盒配置资产 |
| `UDungeonContainerSaveGame` | 保存每个副本的刷新日、待刷新容器集合和已判定容器日 |

## 配置资产

创建主资产 `RobotContainerConfigDataAsset`，并设置以下四张表。表行名必须与结构体中的 `Id` 一致。

### 容器模板表：`FContainerTemplateConfig`

字段：

- `Id`：模板 ID。
- `ItemType`：从物品配置表筛选的道具类型。
- `MinItems` / `MaxItems`：奖励条目数量的闭区间随机范围。
- `LootRareValue`：允许参与随机的最高稀有度值。

### 副本表：`FDungeonConfig`

- `Id`：副本唯一 ID。
- `ContainerIds`：该副本下的副本容器唯一 ID 列表，不允许重复。

### 副本容器表：`FDungeonContainerConfig`

- `Id`：副本容器唯一 ID，必须和场景中 `UDungeonContainerComponent.UniqueId` 一致。
- `DungeonId`：所属副本 ID。
- `TemplateId`：使用的容器模板 ID。
- `RefreshProbability`：1～10 的整数；10 表示 100%，1 表示 10%。每轮刷新只判定一次。

### 刷新触发盒表：`FDungeonRefreshTriggerConfig`

- `Id`：触发盒配置 ID。
- `DungeonId`：进入该触发盒时刷新的副本 ID。

## 场景使用

1. 在场景中放置带 `UDungeonContainerComponent` 的容器 Actor，给每个实例设置唯一 `UniqueId`。
2. 在场景中放置 `ADungeonContainerRefreshBox`，设置 `TriggerId`；系统通过刷新触发盒表解析对应的副本 ID。
3. 玩家服务器权威角色进入刷新盒后，当前游戏日第一次进入会把该副本的全部容器加入待刷新集合；同一天再次进入不会重复刷新。
4. 玩家与某个容器交互时，该容器执行一次概率判定：成功则按模板调用 `GetRandomItemsByType` 生成奖励，失败则保存为空奖励。容器被标记为本轮已处理。
5. 玩家随后调用现有宝箱接口开启、取出物品；奖励对所有玩家共享，并通过现有世界宝箱存档保存。

## 刷新状态

- 游戏日由 `UTimeSubsystem::GetCalendarSnapshot().DayNumber` 提供，服务器权威。
- 副本存档保存 `LastRefreshDay`、`bRefreshPending`、待刷新容器 ID 集合和每个容器的 `ContainerRefreshDays`。
- 同一游戏日内，触发盒不会清空已有奖励，也不会重新掷概率。
- 游戏日变化后进入触发盒，所有副本容器进入待刷新状态；每个容器在自己的第一次交互时独立判定。
- 概率失败也会记录为已处理，直到下一次副本日刷新才会再次判定。

## 服务器接口

```cpp
UDungeonContainerSubsystem* Subsystem =
    GetGameInstance()->GetSubsystem<UDungeonContainerSubsystem>();

// 刷新盒通常自动调用；也可由服务器逻辑主动触发。
Subsystem->Server_EnterDungeon(TEXT("Dungeon_01"), PlayerState);

// 容器组件的 Server_Open / Server_TakeItem / Server_PutItem
// 会在父类宝箱事务前自动确保当前容器已完成本轮刷新判定。
```

客户端不能决定副本 ID、模板、随机结果或刷新概率。所有随机、状态变更和存档写入都在服务器执行。

## 物品槽位

随机生成的每个奖励会获得唯一槽位 `0、1、2...`，避免多个奖励使用 `FItemData` 默认的 0 号槽而在库存初始化校验中被丢弃。
