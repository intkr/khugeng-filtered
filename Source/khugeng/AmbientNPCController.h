#pragma once

#include "CoreMinimal.h"
#include "AIController.h"
#include "AmbientNPCController.generated.h"

UCLASS()
class KHUGENG_API AAmbientNPCController : public AAIController
{
	GENERATED_BODY()
public:
	AAmbientNPCController(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());
	virtual void OnMoveCompleted(FAIRequestID RequestID, const FPathFollowingResult& Result) override;
	void SetSimulationPaused(bool bPaused);
};
