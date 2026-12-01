#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Character.h"
#include "TimerManager.h"
#include "QuestEncounterSpawner.generated.h"

class AQuestGiverActor;
class AQuestActor;
class AQuestEncounterSpawner;

/** Invisible navigation carrier. The cloned quest NPC supplies the visible mesh and dialogue. */
UCLASS(NotBlueprintable)
class KHUGENG_API AQuestApproachCharacter : public ACharacter
{
	GENERATED_BODY()
public:
	AQuestApproachCharacter();
	void StartApproach(APawn* Player, AQuestGiverActor* Visual, AQuestEncounterSpawner* Source);
protected:
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
private:
	void UpdateApproach();
	UPROPERTY(Transient) TObjectPtr<AQuestGiverActor> VisualNPC;
	UPROPERTY(Transient) TObjectPtr<AQuestEncounterSpawner> Spawner;
	TWeakObjectPtr<APawn> TargetPlayer;
	FTimerHandle ApproachTimer;
	FVector Origin;
	FVector LastMeetPoint = FVector::ZeroVector;
	bool bHasMeetPoint = false;
	double Deadline = 0;
	bool bStartedConversation = false;
	bool bDeparting = false;
};

/** Randomly creates a short-lived, navigable quest encounter. No roaming character exists while waiting. */
UCLASS(Blueprintable)
class KHUGENG_API AQuestEncounterSpawner : public AActor
{
	GENERATED_BODY()
public:
	AQuestEncounterSpawner();
	UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="Encounter")
	TObjectPtr<AQuestGiverActor> NPCDefinition;
	/** Default: requests may arrive during any accepted main quest. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Encounter")
	bool bRequireSpecificMainQuest = false;
	UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="Encounter", meta=(EditCondition="bRequireSpecificMainQuest"))
	TObjectPtr<AQuestActor> RequiredMainQuest;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Encounter")
	bool bEnabled = true;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Encounter", meta=(ClampMin="1"))
	float MinimumDelay = 20.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Encounter", meta=(ClampMin="1"))
	float MaximumDelay = 45.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Encounter", meta=(ClampMin="500", Units="cm"))
	float SpawnMinimumDistance = 900.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Encounter", meta=(ClampMin="500", Units="cm"))
	float SpawnMaximumDistance = 1600.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Encounter", meta=(ClampMin="100", Units="cm/s"))
	float RunSpeed = 420.f;
	/** Cap for matching a moving player; stationary approach still uses RunSpeed. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Encounter", meta=(ClampMin="100", Units="cm/s"))
	float CatchUpSpeed = 720.f;
	/** Record this seed with the trial to reproduce the random schedule and spawn candidates. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Encounter")
	int32 RandomSeed = 3401;
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category="Encounter")
	bool bEncounterResolved = false;
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category="Encounter")
	FString LastIssue;
	bool CanScheduleEncounter() const;
	FString GetEligibilityIssue() const;
	void MarkPresented();
	void RecordEncounterEvent(const FString& EventName) const;
protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
private:
	void CheckEncounter();
	bool SpawnEncounter(APawn* Player);
	FTimerHandle SchedulerTimer;
	FRandomStream Random;
	double SpawnAt = -1;
	TWeakObjectPtr<AQuestApproachCharacter> ActiveEncounter;
};
