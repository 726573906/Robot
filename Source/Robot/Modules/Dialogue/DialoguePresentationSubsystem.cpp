#include "DialoguePresentationSubsystem.h"

#include "Blueprint/UserWidget.h"
#include "Engine/GameInstance.h"
#include "Kismet/GameplayStatics.h"
#include "LevelSequence.h"
#include "LevelSequenceActor.h"
#include "LevelSequencePlayer.h"
#include "MediaPlayer.h"
#include "MediaSource.h"
#include "Robot/Core/Player/RobotPlayerController.h"
#include "Robot/Modules/Audio/SoundSubsystem.h"

void UDialoguePresentationSubsystem::ExecuteEndEvents(APlayerController* OwningPlayer,
	const TArray<FDialogueEndEvent>& Events)
{
	if (!OwningPlayer || !OwningPlayer->IsLocalController()) return;
	ActiveSequencePlayers.RemoveAll([](const ULevelSequencePlayer* Player)
	{
		return !IsValid(Player) || !Player->IsPlaying();
	});
	ActiveMediaPlayers.RemoveAll([](const UMediaPlayer* Player)
	{
		return !IsValid(Player) || Player->IsClosed();
	});
	OpenedWidgets.RemoveAll([](const UUserWidget* Widget)
	{
		return !IsValid(Widget) || !Widget->IsInViewport();
	});

	const auto ReportFailure = [OwningPlayer](const FName Code, const FText& Message)
	{
		if (ARobotPlayerController* RobotController = Cast<ARobotPlayerController>(OwningPlayer))
		{
			RobotController->NotifyClientPrompt(Code, Message, ERobotPromptSeverity::Error);
		}
	};
	UGameInstance* GameInstance = GetGameInstance();
	for (const FDialogueEndEvent& Event : Events)
	{
		switch (Event.Type)
		{
		case EDialogueEndEventType::PlaySound:
			if (USoundBase* Sound = Event.Sound.LoadSynchronous())
			{
				UGameplayStatics::PlaySound2D(OwningPlayer, Sound);
			}
			else
			{
				ReportFailure(TEXT("Dialogue.EndEvent.SoundFailed"),
					NSLOCTEXT("RobotPrompt", "DialogueEndSoundFailed", "对话结束音效加载失败。"));
			}
			break;
		case EDialogueEndEventType::PlayMusic:
			if (!Event.EventId.IsNone())
			{
				if (GameInstance && GameInstance->GetSubsystem<USoundSubsystem>())
				{
					GameInstance->GetSubsystem<USoundSubsystem>()->PlayMusic(Event.EventId);
				}
				else
				{
					ReportFailure(TEXT("Dialogue.EndEvent.MusicFailed"),
						NSLOCTEXT("RobotPrompt", "DialogueEndMusicFailed", "对话结束音乐子系统不可用。"));
				}
			}
			else if (USoundBase* Sound = Event.Sound.LoadSynchronous())
			{
				UGameplayStatics::PlaySound2D(OwningPlayer, Sound);
			}
			else
			{
				ReportFailure(TEXT("Dialogue.EndEvent.MusicFailed"),
					NSLOCTEXT("RobotPrompt", "DialogueEndMusicAssetFailed", "对话结束音乐加载失败。"));
			}
			break;
		case EDialogueEndEventType::PlayLevelSequence:
			if (ULevelSequence* Sequence = Event.LevelSequence.LoadSynchronous())
			{
				ALevelSequenceActor* SequenceActor = nullptr;
				FMovieSceneSequencePlaybackSettings PlaybackSettings;
				if (ULevelSequencePlayer* Player = ULevelSequencePlayer::CreateLevelSequencePlayer(
					OwningPlayer, Sequence, PlaybackSettings, SequenceActor))
				{
					ActiveSequencePlayers.Add(Player);
					Player->Play();
				}
				else
				{
					ReportFailure(TEXT("Dialogue.EndEvent.SequenceFailed"),
						NSLOCTEXT("RobotPrompt", "DialogueEndSequencePlayerFailed", "对话结束过场创建失败。"));
				}
			}
			else
			{
				ReportFailure(TEXT("Dialogue.EndEvent.SequenceFailed"),
					NSLOCTEXT("RobotPrompt", "DialogueEndSequenceAssetFailed", "对话结束过场加载失败。"));
			}
			break;
		case EDialogueEndEventType::PlayVideo:
			{
				UMediaPlayer* MediaPlayer = NewObject<UMediaPlayer>(this);
				MediaPlayer->PlayOnOpen = true;
				UMediaSource* MediaSource = Event.MediaSource.IsNull()
					? nullptr : Event.MediaSource.LoadSynchronous();
				const bool bOpened = MediaSource
					? MediaPlayer->OpenSource(MediaSource)
					: (!Event.MediaUrl.IsEmpty() && MediaPlayer->OpenUrl(Event.MediaUrl));
				if (bOpened)
				{
					ActiveMediaPlayers.Add(MediaPlayer);
					OnVideoOpened.Broadcast(MediaPlayer, Event.EventId);
				}
				else
				{
					ReportFailure(TEXT("Dialogue.EndEvent.VideoFailed"),
						NSLOCTEXT("RobotPrompt", "DialogueEndVideoFailed", "对话结束视频打开失败。"));
				}
			}
			break;
		case EDialogueEndEventType::OpenWidget:
			if (UClass* WidgetClass = Event.WidgetClass.LoadSynchronous())
			{
				if (UUserWidget* Widget = CreateWidget<UUserWidget>(OwningPlayer, WidgetClass))
				{
					Widget->AddToViewport(Event.WidgetZOrder);
					OpenedWidgets.Add(Widget);
				}
				else
				{
					ReportFailure(TEXT("Dialogue.EndEvent.WidgetFailed"),
						NSLOCTEXT("RobotPrompt", "DialogueEndWidgetCreateFailed", "对话结束界面创建失败。"));
				}
			}
			else
			{
				ReportFailure(TEXT("Dialogue.EndEvent.WidgetFailed"),
					NSLOCTEXT("RobotPrompt", "DialogueEndWidgetLoadFailed", "对话结束界面加载失败。"));
			}
			break;
		case EDialogueEndEventType::Custom:
			OnCustomEndEvent.Broadcast(Event.EventId, Event.Payload);
			break;
		default:
			break;
		}
	}
}

