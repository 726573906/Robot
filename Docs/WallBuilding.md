# 墙体建筑（C++）

## 功能范围

`AWallBuilding` 是一个没有专用功能的纯结构建筑，继承 `ABaseBuilding`，因此自动具备：

- 建筑放置和占用范围校验
- 建造计时与 `Building` / `Complete` 状态同步
- 最大耐久、当前耐久和服务器伤害处理
- 建筑所有者、唯一 ID、父子关系和世界存档
- 手动拆除校验
- 受到伤害后的摧毁事务、子建筑递归清理和流式 Actor 卸载

墙体本身不创建仓库、制造、种植、维修、核心或其他交互组件。外观和碰撞应由墙体蓝图或资产配置提供。

## 资产配置

为墙体创建一个建筑道具和一行建筑配置：

1. `ItemConfig` 的 `ItemId` 使用墙体道具 ID，`ItemType` 标记为建筑，并将 `Actor` 指向 `AWallBuilding` 或其蓝图子类。
2. `BuildingDataAsset` / 建筑数据表增加同名 `FBuildingConfig` 行。
3. 配置 `Bounds`、`OccupiedBounds`、`MaxChildren`、`Time`、`RecycleTime` 和 `MaxHealth`。
4. 如需通过建筑制造台获取墙体，将该道具 ID 加入 `UBuildingFabricationComponent::CraftableBuildingItemIds`，并增加对应制造配方。

`MaxHealth` 必须大于等于 1；墙体耐久降到 0 后由建筑管理子系统执行服务器摧毁事务，墙体不会返还建筑道具。

## C++ 类型

- 头文件：`Source/Robot/Modules/Buildings/Wall/WallBuilding.h`
- 实现：`Source/Robot/Modules/Buildings/Wall/WallBuilding.cpp`
- 类型：`AWallBuilding`
