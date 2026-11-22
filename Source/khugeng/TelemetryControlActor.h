#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "TelemetryControlActor.generated.h"
class UTelemetryStatusWidget;
class APlayerController;

/** Spawned automatically by telemetry; no level placement or Widget Blueprint wiring required. */
UCLASS(NotBlueprintable, Transient)
class KHUGENG_API ATelemetryControlActor : public AActor
{
	GENERATED_BODY()
public:
	ATelemetryControlActor();
	virtual void Tick(float DeltaSeconds) override;
protected:
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
private:
	void ToggleLost();
	void FinishManualTrial();
	TWeakObjectPtr<APlayerController> Controller;
	UPROPERTY(Transient) TObjectPtr<UTelemetryStatusWidget> HUD;
};
