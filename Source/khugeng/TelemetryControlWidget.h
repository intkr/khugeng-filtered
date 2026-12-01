#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "TelemetryControlWidget.generated.h"

class UTextBlock;
class UBorder;

/** Recording controls built in C++; works without changes to level Blueprints. */
UCLASS()
class KHUGENG_API UTelemetryControlWidget : public UUserWidget
{
	GENERATED_BODY()
public:
	virtual bool Initialize() override;
	virtual void NativeTick(const FGeometry& Geometry, float DeltaTime) override;
private:
	UFUNCTION() void ToggleRecording();
	UFUNCTION() void FinishRecording();
	UPROPERTY(Transient) TObjectPtr<UTextBlock> StatusText;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> ToggleText;
	UPROPERTY(Transient) TObjectPtr<UBorder> RecordingPanel;
	UPROPERTY(Transient) TObjectPtr<UBorder> SelfReportPanel;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> SelfReportText;
	UPROPERTY(Transient) TObjectPtr<UBorder> CompletionPanel;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> CompletionText;
};
