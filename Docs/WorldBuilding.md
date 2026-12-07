# 世界系统建筑

## 实现方案

系统建筑使用现有 `UBuildingManagerSubsystem` 的世界建筑存档，不新增独立存档：

- 配置表只描述初始建筑 Key、建筑 ItemId 和 Transform。
- 运行时仍进入普通建筑 `BuildingMap`、流送、建造状态、耐久和拆除事务。
- 建筑数据新增 `SystemBuildingKey`，用于把运行时建筑与配置稳定关联。
- 世界存档新增 `SuppressedSystemBuildingKeys`，记录已经被玩家收回的系统建筑。

## 配置

创建 `UWorldBuildingConfigDataAsset`，配置 `FWorldBuildingConfig` DataTable。每一行：

| 字段 | 说明 |
|---|---|
| `Key` | 世界建筑稳定 Key，必须与 DataTable 行名一致 |
| `BuildingId` | 已存在于建筑配置表和 Item DataTable 的建筑道具 ID |
| `Transform` | 初始世界位置、旋转和单位缩放 |

主资产名称固定为：`RobotWorldBuildingConfigDataAsset`。

建筑 Item 的 Actor、建筑时间、生命值、Bounds 等仍使用原有建筑配置，不在系统建筑表重复配置。

## 初始化逻辑

服务器加载世界建筑存档和系统建筑配置后执行一次初始化：

1. 先恢复现有世界建筑。
2. 遍历系统建筑配置。
3. 如果对应 Key 已存在运行时建筑，则不重复创建。
4. 如果 Key 在 `SuppressedSystemBuildingKeys` 中，则不创建。
5. 其他配置使用普通 `CreateBuilding` 流程创建，Owner 标记为 `System`，并绑定 `SystemBuildingKey`。
6. 新建建筑写回原有世界建筑存档。

建筑的 `BuildingConfig.Time` 仍然决定建造时间；系统建筑并不会绕过普通建筑的建造状态和 Actor 流送流程。

## 玩家收回行为

玩家通过现有建筑拆除接口收回系统建筑时：

```cpp
BuildingComponent->Req_RemoveBuilding(UniqueId);
```

拆除事务成功完成、返还建筑道具后，系统建筑 Key 会加入 `SuppressedSystemBuildingKeys`。以后服务器重启或世界重新初始化时，该 Key 不会自动重建。

如果玩家之后把返还的建筑道具当作普通建筑重新放置，它是一个普通建筑，不会重新绑定系统 Key，也不会影响系统建筑抑制记录。

## 资产侧工作

本次只实现 C++、配置结构和存档逻辑。还需要在项目资产中创建：

1. `RobotWorldBuildingConfigDataAsset` 主资产。
2. `FWorldBuildingConfig` DataTable 行。
3. 对应建筑 Item 与建筑配置表行。
4. 对应 Actor、网格和碰撞资产。
