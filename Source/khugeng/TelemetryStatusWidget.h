#pragma once
#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "TelemetryStatusWidget.generated.h"
class UTextBlock;
class UBorder;

UCLASS()
class KHUGENG_API UTelemetryStatusWidget : public UUserWidget
{
	GENERATED_BODY()
public:
	virtual bool Initialize() override;
	void UpdateStatus(bool bRecording, bool bLost, int32 Segment, const FString& Error);
private:
	UPROPERTY(Transient) TObjectPtr<UTextBlock> StatusText;
	UPROPERTY(Transient) TObjectPtr<UBorder> Panel;
};
