#pragma once

#include "CoreMinimal.h"
#include "RobotDialogueTypes.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "DialoguePresentationSubsystem.generated.h"

class APlayerController;
class ULevelSequencePlayer;
class UMediaPlayer;
class UUserWidget;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnDialogueCustomEndEvent,
	FName, EventId, const FString&, Payload);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnDialogueVideoOpened,
	UMediaPlayer*, MediaPlayer, FName, EventId);

/** 只负责客户端表现，不参与条件、道具和剧情存档。 */
UCLASS()
class ROBOT_API UDialoguePresentationSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	void ExecuteEndEvents(APlayerController* OwningPlayer,
		const TArray<FDialogueEndEvent>& Events);

	UPROPERTY(BlueprintAssignable, Category="Dialogue")
	FOnDialogueCustomEndEvent OnCustomEndEvent;

	UPROPERTY(BlueprintAssignable, Category="Dialogue")
	FOnDialogueVideoOpened OnVideoOpened;

private:
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMediaPlayer>> ActiveMediaPlayers;

	UPROPERTY(Transient)
	TArray<TObjectPtr<ULevelSequencePlayer>> ActiveSequencePlayers;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UUserWidget>> OpenedWidgets;
};

