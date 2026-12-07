# 建筑回收机（C++）

## 功能

`ABuildingRecyclerBuilding` 是 `AStorageActor` 的专用建筑，直接复用 `UBaseStorageComponent` 的世界仓库存档、多人访问和放入/取出事务。

- 仓库固定 25 格；回收开始前只允许在槽位 `0~9` 放入建筑道具，建筑道具总数最多 10 个。
- 非建筑道具不能放入，回收进行时输入槽锁定；回收完成后产物保留在同一个仓库，所有玩家都可以取出。
- 仓库存在未领取产物时，新的回收请求被拒绝并提示先取走产物。
- 每个建筑道具按 `BuildingFabrication` 配方逐件处理。每个配方材料独立进行 0.3~1.0 的随机返还概率，命中后再按 0.3~1.0 的随机数量比例返还。
- 结算使用持久化随机种子；若 25 格无法容纳完整结果，不提交结果，输入和计时状态保持不变，避免丢失道具。

## 配置

在建筑配置表（`FBuildingConfig`）中新增：

| 字段 | 说明 |
|---|---|
| `Id` | 与 Item DataTable 的建筑道具 ID 相同 |
| `Time` | 建造时间 |
| `RecycleTime` | 回收机建筑这一行的单次回收时间（秒） |
| `MaxHealth`、`Bounds`、`OccupiedBounds` | 与其他建筑相同 |

Item DataTable 的建筑道具必须能通过 `UBuildingManagerSubsystem::IsBuildingItemConfigured` 校验；同一 ID 必须存在 `BuildingFabrication` 分组配方，配方 `Result.ItemId` 指向该建筑道具。

将建筑 Actor 软类配置为 `ABuildingRecyclerBuilding`，并在建筑制造台的 `CraftableBuildingItemIds` 中加入回收机建筑道具。制造台的配置校验已把回收机列为必需建筑类型。

回收概率与数量比例在 `UBuildingRecyclerComponent` 上配置：

- `ReturnProbabilityMin/Max`：默认 `0.3/1.0`。
- `ReturnCountRatioMin/Max`：默认 `0.3/1.0`。

## C++ 调用

```cpp
// 玩家控制器客户端入口；内部先做客户端预检查，再发送服务器请求。
PlayerController->Req_StartBuildingRecycling(RecyclingActor);

// UI 监听结果。
PlayerController->OnBuildingRecycleResult.AddDynamic(this,
    &ThisClass::OnBuildingRecycleResult);

// 查询状态。
UBuildingRecyclerComponent* Recycler =
    RecyclingActor->GetComponentByClass<UBuildingRecyclerComponent>();
Recycler->IsRecycling();
Recycler->GetRemainingRecycleSeconds();
```

仓库仍使用已有接口：`Req_OpenStorage`、`Req_PutStorageItem`、`Req_TakeStorageItem`。回收机的服务器策略会在通用仓库事务提交前再次校验建筑类型、输入数量、回收状态和槽位。

## 完整流程

1. 玩家通过通用仓库接口将建筑道具放入 0~9 槽。
2. 客户端调用 `Req_StartBuildingRecycling`；服务器确认建筑已完成、在交互距离内、输入数量不超过 10、仓库无旧产物、每个建筑均有 `BuildingFabrication` 配方，并预模拟 25 格输出。
3. 服务器将开始时间、结束时间和随机种子写入建筑仓库存档。
4. 到期后按种子结算所有建筑，移除输入并把完整产物写回同一仓库；状态和仓库内容一次保存。
5. 玩家手动使用 `Req_TakeStorageItem` 领取回收产物；仓库清空后才可再次回收。

蓝图资产、网格、UI 和 DataTable 行需要在项目资产侧继续配置；本次只增加 C++ 类、接口、存档字段和配置字段。
