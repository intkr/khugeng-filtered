#include "QuestInteractionActor.h"
#include "QuestGiverActor.h"
#include "QuestActor.h"
#include "QuestJournalSubsystem.h"
#include "QuestInteractionWidget.h"
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "QuestObjectiveActor.h"
#include "Components/InputComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PawnMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Engine/World.h"
#include "EngineUtils.h"

AQuestInteractionActor::AQuestInteractionActor()
{
	PrimaryActorTick.bCanEverTick = false;
	InputPriority = 10;
}

void AQuestInteractionActor::BeginPlay()
{
	Super::BeginPlay();
	for (TActorIterator<AQuestInteractionActor> It(GetWorld()); It; ++It)
	{
		if (*It != this && It->bOwnsInteraction)
		{
			UE_LOG(LogTemp, Warning, TEXT("Only one QuestInteractionActor is needed. Ignoring %s."), *GetName());
			return;
		}
	}
	bOwnsInteraction = true;
	GetWorldTimerManager().SetTimer(PollTimer, this, &AQuestInteractionActor::PollInteraction, .1f, true);
}

void AQuestInteractionActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	GetWorldTimerManager().ClearTimer(PollTimer);
	CloseDialogue();
	if (LocalController.IsValid()) DisableInput(LocalController.Get());
	if (HUD) HUD->RemoveFromParent();
	Super::EndPlay(EndPlayReason);
}

void AQuestInteractionActor::PollInteraction()
{
	APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0);
	if (!PC || !PC->IsLocalController() || !PC->GetLocalPlayer() || !PC->GetPawn()) return;
	if (LocalController.Get() != PC)
	{
		CloseDialogue();
		if (LocalController.IsValid()) DisableInput(LocalController.Get());
		LocalController = PC;
		EnableInput(PC);
		InputComponent->ClearActionBindings();
		InputComponent->KeyBindings.Reset();
		InputComponent->BindKey(InteractKey, IE_Pressed, this, &AQuestInteractionActor::Interact);
		InputComponent->BindKey(CycleQuestKey, IE_Pressed, this, &AQuestInteractionActor::CycleQuest);
		InputComponent->BindKey(CloseDialogueKey, IE_Pressed, this, &AQuestInteractionActor::RejectQuest);
		if (HUD) HUD->RemoveFromParent();
		if (ReplacedTrackerWidgetClass)
		{
			TArray<UUserWidget*> OldTrackers;
			UWidgetBlueprintLibrary::GetAllWidgetsOfClass(this, OldTrackers, ReplacedTrackerWidgetClass, true);
			for (UUserWidget* Tracker : OldTrackers) if (Tracker && Tracker->GetOwningPlayer() == PC) Tracker->RemoveFromParent();
		}
		HUD = CreateWidget<UQuestInteractionWidget>(PC);
		if (HUD) HUD->AddToPlayerScreen(20);
		if (UQuestJournalSubsystem* Journal = GetWorld()->GetSubsystem<UQuestJournalSubsystem>())
			Journal->RecordEvent(TEXT("interaction_ready"), Journal->GetTrackedQuest());
	}
	UpdateJournalHUD();
	if (bDialogueOpen)
	{
		if (!DialogueNPC.IsValid() || FVector::Dist(PC->GetPawn()->GetActorLocation(), DialogueNPC->GetActorLocation()) > DialogueNPC->InteractionDistance * 1.5f)
			CloseDialogue();
		return;
	}
	NearbyNPC = FindNearbyNPC();
	if (HUD)
	{
		HUD->UpdatePrompt(NearbyNPC.IsValid()
			? FText::Format(NSLOCTEXT("QuestInteraction", "TalkPrompt", "[{0}] {1}와 대화"), InteractKey.GetDisplayName(), NearbyNPC->DisplayName)
			: FText::GetEmpty());
	}
}

AQuestGiverActor* AQuestInteractionActor::FindNearbyNPC() const
{
	APlayerController* PC = LocalController.Get();
	APawn* Player = PC ? PC->GetPawn() : nullptr;
	if (!Player) return nullptr;
	AQuestGiverActor* Best = nullptr;
	double BestDistance = TNumericLimits<double>::Max();
	for (TActorIterator<AQuestGiverActor> It(GetWorld()); It; ++It)
	{
		if (!It->IsAvailableForInteraction()) continue;
		const double Distance = FVector::DistSquared(Player->GetActorLocation(), It->GetActorLocation());
		if (Distance > FMath::Square(It->InteractionDistance) || Distance >= BestDistance) continue;
		if (bRequireLineOfSight)
		{
			FVector ViewLocation;
			FRotator ViewRotation;
			PC->GetPlayerViewPoint(ViewLocation, ViewRotation);
			FCollisionQueryParams Params(SCENE_QUERY_STAT(QuestNPCVisibility), false, Player);
			Params.AddIgnoredActor(*It);
			FHitResult Hit;
			if (GetWorld()->LineTraceSingleByChannel(Hit, ViewLocation, It->GetActorLocation() + FVector(0,0,100), ECC_Visibility, Params)) continue;
		}
		Best = *It;
		BestDistance = Distance;
	}
	return Best;
}

void AQuestInteractionActor::Interact()
{
	APlayerController* PC = LocalController.Get();
	if (!bOwnsInteraction || !PC || !PC->GetPawn()) return;
	if (!bDialogueOpen)
	{
		TryStartConversation(FindNearbyNPC());
		return;
	}
	if (!DialogueNPC.IsValid()) { CloseDialogue(); return; }
	if (!bOfferVisible)
	{
		if (DialogueIndex + 1 < DialogueNPC->DialogueLines.Num()) ++DialogueIndex;
		else bOfferVisible = true;
		RefreshDialogue();
		return;
	}
	AQuestActor* Quest = DialogueNPC->QuestToOffer;
	UQuestJournalSubsystem* Journal = GetWorld()->GetSubsystem<UQuestJournalSubsystem>();
	if (Journal && IsValid(Quest) && !Quest->bQuestCompleted)
	{
		if (Quest->bQuestActive) Journal->TrackQuest(Quest);
		else
		{
			FText Reason;
			if (!Journal->CanAcceptQuest(Quest, Reason)) { RefreshDialogue(); return; }
			Quest->bUseRandomObjectives = false;
			if (Journal->AcceptQuest(Quest) && DialogueNPC.IsValid()) DialogueNPC->OnQuestAccepted();
		}
	}
	CloseDialogue();
}

bool AQuestInteractionActor::TryStartConversation(AQuestGiverActor* NPC)
{
	APlayerController* PC = LocalController.Get();
	if (!bOwnsInteraction || bDialogueOpen || !PC || !PC->GetPawn() || !IsValid(NPC) || !NPC->IsAvailableForInteraction()) return false;
	if (FVector::Dist(PC->GetPawn()->GetActorLocation(), NPC->GetActorLocation()) > NPC->InteractionDistance) return false;
	FVector Eye; FRotator Rotation;
	PC->GetPlayerViewPoint(Eye, Rotation);
	FCollisionQueryParams Params(SCENE_QUERY_STAT(QuestApproachVisibility), false, PC->GetPawn());
	Params.AddIgnoredActor(NPC);
	if (NPC->GetAttachParentActor()) Params.AddIgnoredActor(NPC->GetAttachParentActor());
	FHitResult Hit;
	if (bRequireLineOfSight && GetWorld()->LineTraceSingleByChannel(Hit, Eye, NPC->GetActorLocation() + FVector(0,0,100), ECC_Visibility, Params)) return false;
	DialogueNPC = NPC;
	bDialogueOpen = true;
	DialogueIndex = 0;
	AQuestActor* Quest = DialogueNPC->QuestToOffer;
	bOfferVisible = DialogueNPC->DialogueLines.IsEmpty() || (IsValid(Quest) && (Quest->bQuestActive || Quest->bQuestCompleted));
	PC->SetIgnoreMoveInput(true);
	PC->SetIgnoreLookInput(true);
	bInputLockedForDialogue = true;
	if (UPawnMovementComponent* Movement = PC->GetPawn()->GetMovementComponent()) Movement->StopMovementImmediately();
	if (UQuestJournalSubsystem* Journal = GetWorld()->GetSubsystem<UQuestJournalSubsystem>())
		Journal->BeginDialogue(DialogueNPC->GetStableNPCId());
	DialogueNPC->NotifyConversationStarted();
	RefreshDialogue();
	return true;
}

void AQuestInteractionActor::RejectQuest()
{
	if (bDialogueOpen && DialogueNPC.IsValid())
	{
		AQuestActor* Quest = DialogueNPC->QuestToOffer;
		if (IsValid(Quest) && !Quest->bQuestActive && !Quest->bQuestCompleted)
			if (UQuestJournalSubsystem* Journal = GetWorld()->GetSubsystem<UQuestJournalSubsystem>())
				Journal->RecordEvent(bOfferVisible ? TEXT("quest_declined") : TEXT("quest_offer_dismissed"), Quest);
	}
	CloseDialogue();
}

void AQuestInteractionActor::RefreshDialogue()
{
	if (!HUD || !DialogueNPC.IsValid()) return;
	AQuestGiverActor* NPC = DialogueNPC.Get();
	FText Body;
	FText Action = NSLOCTEXT("QuestInteraction", "Next", "다음");
	if (!bOfferVisible && NPC->DialogueLines.IsValidIndex(DialogueIndex)) Body = NPC->DialogueLines[DialogueIndex];
	else if (AQuestActor* Quest = IsValid(NPC->QuestToOffer) ? NPC->QuestToOffer.Get() : nullptr)
	{
		if (Quest->bQuestCompleted)
		{
			Body = NPC->CompletedDialogue;
			Action = NSLOCTEXT("QuestInteraction", "Close", "대화 마치기");
		}
		else if (Quest->bQuestActive)
		{
			Body = FText::Format(NSLOCTEXT("QuestInteraction", "Progress", "{0}\n\n{1}"), NPC->InProgressDialogue, Quest->GetCurrentObjectiveInstruction());
			Action = NSLOCTEXT("QuestInteraction", "Track", "이 부탁 추적하기");
		}
		else
		{
			UQuestJournalSubsystem* Journal = GetWorld()->GetSubsystem<UQuestJournalSubsystem>();
			FText Reason;
			if (Journal && !Journal->CanAcceptQuest(Quest, Reason))
			{
				Body = Reason;
				Action = NSLOCTEXT("QuestInteraction", "Unavailable", "수락 불가");
			}
			else
			{
				const FText Type = Quest->QuestType == EQuestType::Main ? NSLOCTEXT("QuestInteraction", "Main", "메인 퀘스트") : NSLOCTEXT("QuestInteraction", "Side", "서브퀘스트");
				AQuestObjectiveActor* First = nullptr;
				for (AQuestObjectiveActor* Objective : Quest->GetConfiguredObjectives()) if (IsValid(Objective)) { First = Objective; break; }
				Body = FText::Format(NSLOCTEXT("QuestInteraction", "Offer", "[{0}] {1}\n\n첫 번째 목적지: {2}\n이 부탁을 맡아 주시겠어요?"),
					Type, FText::FromString(Quest->GetTelemetryQuestName()), First ? First->ObjectiveName : FText::GetEmpty());
				Action = NSLOCTEXT("QuestInteraction", "Accept", "수락하기");
			}
		}
	}
	else
	{
		Body = NSLOCTEXT("QuestInteraction", "NoQuest", "좋은 하루 보내세요.");
		Action = NSLOCTEXT("QuestInteraction", "Close", "대화 마치기");
	}
	HUD->ShowDialogue(NPC->DisplayName, Body);
	const bool bCanDecline = bOfferVisible && IsValid(NPC->QuestToOffer) && !NPC->QuestToOffer->bQuestActive && !NPC->QuestToOffer->bQuestCompleted;
	HUD->UpdatePrompt(FText::Format(NSLOCTEXT("QuestInteraction", "DialogueKeysExplicit", "[{0}] {1}     [{2}] {3}"),
		InteractKey.GetDisplayName(), Action, CloseDialogueKey.GetDisplayName(), bCanDecline ? NSLOCTEXT("QuestInteraction", "Decline", "거부하기") : NSLOCTEXT("QuestInteraction", "Dismiss", "닫기")));
}

void AQuestInteractionActor::CloseDialogue()
{
	if (!bDialogueOpen) return;
	if (UQuestJournalSubsystem* Journal = GetWorld()->GetSubsystem<UQuestJournalSubsystem>()) Journal->EndDialogue();
	if (bInputLockedForDialogue && LocalController.IsValid())
	{
		LocalController->SetIgnoreMoveInput(false);
		LocalController->SetIgnoreLookInput(false);
	}
	bInputLockedForDialogue = false;
	bDialogueOpen = false;
	if (DialogueNPC.IsValid()) DialogueNPC->NotifyConversationEnded();
	DialogueNPC.Reset();
	if (HUD) { HUD->HideDialogue(); HUD->UpdatePrompt(FText::GetEmpty()); }
}

void AQuestInteractionActor::CycleQuest()
{
	if (!bOwnsInteraction || bDialogueOpen) return;
	if (UQuestJournalSubsystem* Journal = GetWorld()->GetSubsystem<UQuestJournalSubsystem>()) Journal->CycleTrackedQuest();
	UpdateJournalHUD();
}

void AQuestInteractionActor::UpdateJournalHUD()
{
	if (!HUD) return;
	UQuestJournalSubsystem* Journal = GetWorld()->GetSubsystem<UQuestJournalSubsystem>();
	AQuestActor* Quest = Journal ? Journal->GetTrackedQuest() : nullptr;
	if (!Quest)
	{
		HUD->UpdateJournal(NSLOCTEXT("QuestInteraction", "FreeRoam", "자유 탐색\n\n공원을 둘러보고 사람들과 이야기해 보세요."));
		return;
	}
	int32 MainCount = 0, SideCount = 0;
	for (AQuestActor* Active : Journal->GetActiveQuests())
	{
		if (Active->QuestType == EQuestType::Main) ++MainCount;
		else ++SideCount;
	}
	HUD->UpdateJournal(FText::Format(NSLOCTEXT("QuestInteraction", "Journal", "[{0}] {1}\n목표 {2}/{3}\n{4}\n\n진행 중: 메인 {5}개 · 서브 {6}개\n[{7}] 추적할 퀘스트 전환"),
		Quest->QuestType == EQuestType::Main ? NSLOCTEXT("QuestInteraction", "MainShort", "메인") : NSLOCTEXT("QuestInteraction", "SideShort", "서브"),
		FText::FromString(Quest->GetTelemetryQuestName()), FText::AsNumber(Quest->CurrentObjectiveIndex + 1),
		FText::AsNumber(Quest->SelectedObjectives.Num()), Quest->GetCurrentObjectiveInstruction(),
		FText::AsNumber(MainCount), FText::AsNumber(SideCount), CycleQuestKey.GetDisplayName()));
}
