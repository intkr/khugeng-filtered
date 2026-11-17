#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "AmbientActivityPoint.generated.h"

class UArrowComponent;

UENUM(BlueprintType)
enum class EAmbientActivity : uint8
{
	Rest,
	LookAround,
	Conversation,
	Dance
};

/** A destination with reservable standing positions. Place the origin at ground level. */
UCLASS(Blueprintable)
class KHUGENG_API AAmbientActivityPoint : public AActor
{
	GENERATED_BODY()
public:
	AAmbientActivityPoint();
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Ambient|Point")
	TObjectPtr<UArrowComponent> FacingArrow;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Point")
	FName PointId;
	// Points sharing a zone must belong to the same connected navigation region.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Point")
	FName NavigationZone;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Point")
	EAmbientActivity Activity = EAmbientActivity::Rest;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Point")
	bool bEnabled = true;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Point", meta=(ClampMin="0.0"))
	float SelectionWeight = 1.f;
	// One transform per person, relative to this actor. +X is the facing direction.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Point", meta=(MakeEditWidget=true))
	TArray<FTransform> StandingSlots;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Point", meta=(ClampMin="1.0", Units="s"))
	float MinStaySeconds = 8.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Point", meta=(ClampMin="1.0", Units="s"))
	float MaxStaySeconds = 20.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Point", meta=(ClampMin="1.0", Units="s"))
	float PartnerWaitSeconds = 15.f;
	// Optional view target for Rest/LookAround. Otherwise use the slot's rotation.
	UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="Ambient|Point")
	TObjectPtr<AActor> LookAtActor;
	UFUNCTION(BlueprintPure, Category="Ambient|Point")
	int32 GetAvailableSlots() const;
	UFUNCTION(BlueprintPure, Category="Ambient|Point")
	int32 GetArrivedCount() const;
	FTransform GetSlotTransform(int32 Index) const;
	int32 Reserve(AActor* Person);
	void Release(AActor* Person);
	void MarkArrived(AActor* Person);
	bool IsReservedBy(AActor* Person, int32 Index) const;
	bool IsSpeakingTurn(int32 Slot, double Now) const;
private:
	TMap<int32, TWeakObjectPtr<AActor>> Reservations;
	TSet<TWeakObjectPtr<AActor>> Arrivals;
	double ConversationStartTime = 0.0;
};
