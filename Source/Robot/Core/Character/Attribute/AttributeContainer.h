
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "UObject/Object.h"
#include "AttributeContainer.generated.h"

using FinalAttrHandler = TFunction<float(const TMap<FGameplayTag, float>&)>;

/** 保存当前节点属性，并递归累加全部子容器形成当前节点总属性。 */
UCLASS(BlueprintType)
class ROBOT_API UAttributeContainer : public UObject
{
	GENERATED_BODY()

protected:
	/** 当前节点与全部子节点的递归累加缓存。 */
	TMap<FGameplayTag, float> XAttribute;
	/** 只属于当前节点的属性，不包含父节点或子节点。 */
	TMap<FGameplayTag, float> CurrentXAttribute;
	bool XChanged = true;
	UPROPERTY()
	TObjectPtr<UAttributeContainer> Parent = nullptr;
	UPROPERTY()
	TMap<FString, TObjectPtr<UAttributeContainer>> Children;
	FString Key;

	void ValidateXAttribute();
	void Invalidate();

public:
	bool SetKey(const FString& NewKey);
	/** 返回稳定容器 Key。 */
	UFUNCTION(BlueprintPure)
	const FString& GetKey() const { return Key; }
	/** 整表初始化当前节点属性，不修改任何其他层。 */
	bool InitCurrentAttribute(const TMap<FGameplayTag, float>& Attributes);
	/** 修改当前节点的单项属性，不修改任何其他层。 */
	bool SetCurrentAttribute(const FGameplayTag& Attribute, float Value);
	bool HasCurrentAttribute(const FGameplayTag& Attribute) const
	{
		return CurrentXAttribute.Contains(Attribute);
	}
	/** 返回当前节点的单项属性；不存在时返回零。 */
	float GetCurrentXAttr(const FGameplayTag& Attribute) const;
	/** 返回当前节点属性 Map，不包含子节点。 */
	const TMap<FGameplayTag, float>& GetCurrentAttribute() const { return CurrentXAttribute; }
	/** 客户端应用服务器复制的递归总属性快照。 */
	bool ApplyReplicatedXAttribute(const TMap<FGameplayTag, float>& Attributes);

	UFUNCTION()
	static void AddAttr(TMap<FGameplayTag, float>& AttributeWillAdd,
		const TMap<FGameplayTag, float>& ConfigAttribute);
	UFUNCTION()
	static float GetAttrValue(const TMap<FGameplayTag, float>& Attributes, const FGameplayTag& Key);

	static const TMap<FGameplayTag, FinalAttrHandler>& FinalAttrHandlers();
	static bool IsDerivedAttribute(const FGameplayTag& Attribute);
	float GetFinalDamage();

	/** 返回当前节点与全部子节点累加后的总属性 Map。 */
	UFUNCTION(BlueprintCallable)
	const TMap<FGameplayTag, float>& GetAllXAttribute();
	/** 获取基础累加属性或已注册的 Final 属性。 */
	UFUNCTION(BlueprintCallable)
	float GetXAttr(const FGameplayTag& AttrKey);
	UAttributeContainer* GetChild(const FString& ChildKey) const;
	void GetChildKeys(TArray<FString>& OutKeys) const;
	bool AddChild(UAttributeContainer* Child);
	bool RemoveChild(const FString& ChildKey);
};
