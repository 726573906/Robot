# 雷达核心 C++ 功能说明

## 功能闭环

雷达核心沿用机械核心的 DataTable、背包、装备槽、维修和损坏流程，不增加独立存档。配置行将 `EquipmentType` 设置为 `Robot.Core.Equipment.Radar` 后，该核心在有效运行时提供雷达地图状态：

- 装备核心并完成运行态刷新：向拥有者发送“打开地图”请求。
- 卸下核心：运行态刷新后发送“关闭地图”请求。
- 核心受损到不可用状态：发送“关闭地图”请求。
- 多个核心同时装备时，只要仍有一个未损坏的雷达核心，状态就是打开。
- 玩家退出或核心运行态重建时，会再次发送当前状态，便于外部界面同步。

地图本身的打开、关闭、绘制和标记逻辑不在本模块实现。

## 配置

在机械核心配置表 `FMechanicalCoreConfig` 对应行设置：

```text
Id = RadarCore_01
EquipmentType = Robot.Core.Equipment.Radar
Attributes = 至少一个有效核心属性
AttributeRepairs = 为正值属性配置维修材料
```

`Id` 必须与机械核心物品 ID、DataTable 行名一致。雷达核心不能同时配置宠物、攻击伤害类型或主动技能。核心仍需满足原机械核心配置校验。

## C++ 接口

### 运行态查询

```cpp
UMechanicalCoreSubsystem* Cores = GetGameInstance()->GetSubsystem<UMechanicalCoreSubsystem>();
const bool bMapShouldBeOpen = Cores && Cores->HasEquippedRadarCore(UserId);
```

`HasEquippedRadarCore` 只返回当前角色复制运行态中是否存在 `EquipmentType=Radar` 且未损坏的核心。

### 机械核心子系统事件

绑定 `UMechanicalCoreSubsystem::OnRadarMapVisibilityChanged`：

```cpp
// UserKey 为 RobotPlayerIdentity::MakeKey(UserId) 的字符串
void OnRadarMapVisibilityChanged(const FString& UserKey, bool bOpen);
```

该事件在服务器运行态刷新后广播，适合服务器侧 UI/状态桥接。模块不在事件中实现地图。

### 玩家拥有者接口

`ARobotPlayerController` 提供客户端事件：

```cpp
UPROPERTY(BlueprintAssignable, Category="Radar|Map")
FOnRobotRadarMapVisibilityChanged OnRadarMapVisibilityChanged;
```

事件参数 `bOpen=true` 表示打开地图，`false` 表示关闭地图。外部 UI 绑定该事件即可实现具体地图行为；`Client_RadarMapVisibilityChanged` 是内部拥有者 RPC，不应由业务层直接调用。

如果 UI 绑定事件时机晚于首次通知，可通过 `ARobotPlayerController::IsRadarMapOpenRequested()` 查询最近一次服务器状态。

## 调用时序

```text
装备/卸下/损坏核心
        -> UMechanicalCoreSubsystem::RefreshEquippedCoreRuntime
        -> 计算是否存在有效雷达核心
        -> OnRadarMapVisibilityChanged(UserKey, bOpen)
        -> PlayerController->Client_RadarMapVisibilityChanged(bOpen)
        -> 外部地图 UI 自行打开或关闭
```

## 资产与蓝图边界

本次只增加 C++ 配置字段、运行态查询和打开/关闭通知接口，不创建地图资产、不实现地图 UI，也不增加蓝图逻辑。后续只需在机械核心 DataTable 增加雷达核心行，并由地图模块绑定控制器事件。
