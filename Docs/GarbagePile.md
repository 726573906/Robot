# 垃圾堆功能（C++）

垃圾堆使用 `AGarbagePileBuilding`，继承现有 `AStorageActor`，因此内容是世界公共数据，所有玩家看到并操作同一份仓库。

## 配置

创建 `UGarbagePileConfigDataAsset`，配置一张 `FGarbagePileConfig` DataTable。每行包含：

- `Id`：垃圾堆配置 ID，必须与表行名一致；Actor 的 `GarbagePileId` 默认取建筑 ItemId，也可以在类默认值中显式指定。
- `Items`：普通刷新物品及数量。
- `RefreshIntervalSeconds`：垃圾堆清空后的刷新间隔。
- `EasterEggItemId`：允许玩家放入的彩蛋道具 ID。
- `EasterEggTriggerIntervalSeconds`：彩蛋道具放入后，下一次打开前必须等待的时间。
- `EasterEggRewards`：彩蛋奖励物品列表。
- `EasterEggTriggerCount`：该垃圾堆总共允许触发的次数，次数绑定建筑唯一 ID，不绑定玩家。

将建筑 Item DataTable 的 Actor 类设置为 `AGarbagePileBuilding`，并保证所有普通物品、彩蛋道具和奖励物品存在 Item 配置。

## 使用接口

垃圾堆沿用公共仓库接口：

```cpp
PlayerController->Req_OpenStorage(GarbagePileActor);
PlayerController->Req_TakeStorageItem(GarbagePileActor, Slot, Count);
PlayerController->Req_PutStorageItem(GarbagePileActor, InventorySlot, StorageSlot, 1);
```

服务器额外限制：

- 只能放入配置的彩蛋道具，且一次只能放 1 个；
- 普通道具不能放入；
- 取出、打开和放入都要经过距离、存档、玩家就绪状态校验；
- 打开操作由 `AGarbagePileBuilding::Server_OpenStorage` 处理，不会绕过世界仓库事务。

## 状态闭环

1. 第一次打开：生成 `Items`，设置 `bGarbageInitialized`；如果配置列表为空，则记录当前空仓时间。
2. 仓库有内容：再次打开只返回相同内容，不更新普通刷新时间。
3. 玩家取走最后一件：公共存档记录空仓时间戳。
4. 后续打开：只有空仓时间达到 `RefreshIntervalSeconds` 才重新生成普通物品；刷新不会重新计时。
5. 玩家放入彩蛋道具：在放入事务真正保存成功后记录时间戳。
6. 下一次打开且达到彩蛋间隔：清空仓库，写入彩蛋奖励，并增加垃圾堆自己的触发次数。
7. 达到 `EasterEggTriggerCount` 后再次放入彩蛋道具不会再转化；该道具会保持在仓库中，因此也会继续阻止普通刷新，直到玩家取走。

状态字段与仓库内容写入同一份世界存档，跨玩家、跨服务器重启保持一致。实现只包含 C++、配置结构和接口说明，不包含蓝图网格、UI 或 DataTable 资产行。
