# 种植与种子杂交模块

## 功能闭环

种植状态完全由 `UPlantingSubsystem` 管理，并保存到世界级存档槽 `Service.Planting`。一条种植或杂交数据只关联一个建筑 `BuildingUniqueId`，Actor 流送卸载只解除运行时注册，不删除存档；建筑被拆除或摧毁时由 `HandleServerDismantled()` 调用 `Server_RemoveBuildingState()`，种子、生长、待领取结果和杂交数据全部丢弃。

种植器流程：放入一粒种子并开始生长 → 可使用催熟道具 → 到期后按当前世界季节结算变异 → 玩家手动收获到背包。收获不是自动发放。

杂交器流程：分别放入两粒不同种子 → 开始前可取回 → 玩家手动开始后种子被消耗 → 到期后玩家手动领取。配置中不存在的组合固定等待 60 秒并失败；相同种子不能开始杂交。

所有背包增减均使用 `UInventorySubsystem` 持久化事务；世界状态保存失败时会回滚对应背包变化。建筑状态以无 Map 的轻量视图复制给所有客户端。

## 后续资产配置

1. 创建两个 DataTable：
   - Row Structure 选择 `FPlantingConfig`。
   - Row Structure 选择 `FSeedHybridConfig`。
2. 创建 `UPlantingConfigDataAsset` 资产，资产名必须为 `RobotPlantingConfigDataAsset`，并绑定上述两张表。
3. 种植建筑蓝图父类选 `APlantingBuilding`；杂交建筑蓝图父类选 `ASeedHybridBuilding`。把对应建筑类写入现有建筑配置的 Actor 字段。
4. 种子和产物都必须已存在于物品配置表。

`FPlantingConfig` 字段：

| 字段 | 含义 |
| --- | --- |
| `Id` | 种植配置 ID，必须与 DataTable RowName 相同 |
| `SeedItemId` | 种子道具 ID |
| `GrowthSeconds` | 生长秒数 |
| `MatureItemId` | 普通成熟产物 ID |
| `MutatedItemId` | 变异产物 ID；为空时不会变异 |
| `HarvestCount` | 收获数量 |
| `MutationSeason` | 可发生变异的世界季节 ID |
| `MutationChancePercent` | 对应季节的基础变异概率，0~100 |

`FSeedHybridConfig` 字段：

| 字段 | 含义 |
| --- | --- |
| `Key` | 配置主键，必须与 RowName 相同 |
| `SeedItemId1/2` | 两种不同种子；查询时不区分顺序 |
| `SuccessChancePercent` | 成功概率，0~100 |
| `ResultItemId` | 成功产物 ID |
| `HybridSeconds` | 杂交所需秒数 |

催熟物品的 `ItemConfig.Type` 配置为字符串 `"5000"`（`UItemType::PlantAccelerator`）。`Data1`、`Data2`、`Data3` 都是字符串字段，种植模块只在使用处做安全范围转换：

- `Data1`：减少的生长秒数，空/非法/负数按 0，并安全扩展为 `int64` 参与时间计算。
- `Data2`：追加的变异概率，空/非法按 0，并限制在 0~100。
- 其他季节的最终变异概率恒为 0；追加概率只在配置季节生效。
- 作物已经成熟时使用催熟物品返回 `AlreadyMature`，不会消耗道具，并显示“作物已经成熟，请直接收获”。

## 前端/蓝图接口

所有正式请求都从本地玩家拥有的 `ARobotPlayerController` 发起：

```text
Req_PlantSeed(BuildingActor, InventorySlot)
Req_UsePlantAccelerator(BuildingActor, InventorySlot)
Req_HarvestPlant(BuildingActor, InventorySlot)

Req_PutHybridSeed(BuildingActor, InventorySlot, HybridSlot) // HybridSlot: 0 或 1
Req_TakeHybridSeed(BuildingActor, HybridSlot, InventorySlot)
Req_StartSeedHybrid(BuildingActor)
Req_CollectSeedHybrid(BuildingActor, InventorySlot)
```

结果统一通过 `OnPlantingOperationResult(Result, ItemId, ItemCount)` 返回。`EPlantingOperationResult`：

- `Accepted`：请求成功，计时或状态已建立。
- `Mature`：收获或杂交结算完成；失败的杂交返回空 ItemId、数量 0。
- `NotReady`：尚未成熟/完成。
- `AlreadyMature`：已成熟，拒绝继续使用催熟物品。
- `InventoryRejected`：背包物品不足、目标槽不兼容或无空间。
- `NotFound` / `Invalid`：配置、建筑、距离或状态无效。

界面读取：

- `UPlantingBuildingComponent::GetPlantingView()`：种植 ID、种子 ID、生长状态、成熟时间。
- `UPlantingBuildingComponent::IsPlantingWorking()`：是否含种子或正在生长。
- `USeedHybridBuildingComponent::GetHybridView()`：两种种子、运行/完成/成功状态、结果和完成时间。
- `USeedHybridBuildingComponent::IsHybridWorking()`：是否有种子、正在杂交或存在待结算结果。
- 服务器通用查询：`UPlantingSubsystem::IsBuildingWorking(BuildingUniqueId)`。

## 时间与拆除规则

生长和杂交使用与建筑模块一致的服务器世界运行时间。建筑主动拆除或因伤害摧毁时，不阻止拆除，也不返还内部种子或产物；模块状态会随建筑 ID 清除。普通关卡流送卸载不会清除状态，重新生成 Actor 后会按建筑 ID 恢复。
