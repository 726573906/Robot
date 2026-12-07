# 玩家身份与 UserId 调整说明

## 身份分层

系统现在区分两种身份：

| 身份 | 类型 | 来源 | 用途 |
|---|---|---|---|
| 平台身份 | `FUniqueNetIdRepl` | Online Subsystem，服务器登录时取得 | 登录认证、云存档定位、旧存档兼容 |
| 玩家身份 | `PlayerAccountId`（GUID 字符串） | 服务器创号/首次认证入服时生成 | 游戏内玩家归属、角色、世界房主和玩家数据绑定 |

客户端不能指定或覆盖 `PlayerAccountId`。服务器从已认证的 `PlayerState` 读取平台身份，再从角色档案恢复玩家身份。

## 创号和存档流程

1. 服务器验证 `PlayerState->GetUniqueId()`。
2. 首次创号时生成 `FGuid` 格式的 `PlayerAccountId`。
3. 角色档案保存 `OwnerId`（平台身份绑定键）和 `PlayerAccountId`。
4. 角色激活时，服务器把 `PlayerAccountId` 写入 `ARobotPlayerState` 并复制给客户端。
5. 玩家存档的 `UBaseSaveGame::PlayerAccountId` 由服务器保存流程写入，形成平台身份与玩家身份的关联。

旧角色档案没有 `PlayerAccountId` 时，服务器第一次通过角色校验后补发并回写；不会改变原有平台 `OwnerId`。

## 接口规则

- 客户端请求只传业务参数，例如物品、槽位、建筑和目标对象。
- 客户端读取的身份接口命名为 `Client_GetPlatformUserId`，明确它只是本地平台身份，不是服务器玩家身份。
- 服务器内部仍可使用 `FUniqueNetIdRepl` 调用平台云存档和生命周期接口，但来源必须是当前 `PlayerState` 或服务器生命周期记录。
- `URPCActorComponent::Server_GetOwningPlayerAccountId` 和 `RobotPlayerComponentUtil::GetServerPlayerAccountId` 用于读取当前拥有者的服务器玩家身份。
- `UServerSubsystem::GetPlayerAccountId` 和 `GetPlatformUserId` 提供服务器内部的双向关联；反查只对当前在线且已进入生命周期的玩家有效。
- 世界玩家列表、房主权限和踢人目标优先使用 `PlayerAccountId`；旧 `UserId` 字段仅保留兼容旧 UI、旧世界和旧存档。
- 宠物 Actor 同步 `OwnerPlayerAccountId`；`OwnerUserId` 仅作为平台身份兼容字段。

## 兼容策略

平台身份仍作为本地/云存档路径和 Online Subsystem 文件接口的定位键，避免现有存档丢失。`PlayerAccountId` 是新的游戏域身份，后续新增玩家归属数据应优先保存该值，不应让客户端提交 `UserId` 作为所有权依据。

## 审计结论

当前代码中仍能看到大量 `FUniqueNetIdRepl UserId`，但它们属于以下服务器内部用途，不是未处理的客户端身份参数：

- `UServerSubsystem` 生命周期事件和存档参与者回调。
- Online Subsystem 云文件读写及旧本地存档目录迁移。
- 背包、核心、任务、天赋、货币、商店、宠物和交易事务的服务器内部键。
- 角色档案按平台身份查找，然后校验并恢复 `PlayerAccountId`。

已经移除或改造的客户端权威身份入口：

- 死亡掉落和旧储物蓝图接口不再接收 `UserId`，从 `PlayerState` 获取。
- RPC 通用物品辅助函数不再接收无效的 `UserId` 参数，内部自动解析拥有者。
- 世界踢人接口改为接收 `TargetPlayerAccountId`，服务器只匹配在线 `PlayerState` 的玩家身份。
- 建筑创建/拆除的新所有权校验优先使用 `PlayerAccountId`，旧建筑回退平台键。
- 宠物和宠物仓库同步 `OwnerPlayerAccountId`。
- 宠物 Actor 初始化、宠物仓库初始化和建筑校验接口不再接收调用者传入的 `UserId`，分别从宠物所属 `PlayerState` 或组件所有者自动解析。

因此，剩余 `UserId` 不能简单批量替换成 GUID：云存档和平台认证必须继续使用 `FUniqueNetIdRepl`。它们的可信来源已经限定为服务器登录身份、`PlayerState` 或服务器生命周期记录。

