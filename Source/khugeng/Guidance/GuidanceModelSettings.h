// Project Settings > Plugins > Guidance Models 에서 Intent 모델과 Lostness 알고리즘을 고른다.
// 값은 Config/DefaultGame.ini에 저장되며, 다음 PIE 실행 때 Python 서버 프로세스의 환경변수로 넘어간다.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"

#include "GuidanceModelSettings.generated.h"

UENUM(BlueprintType)
enum class EGuidanceIntentModel : uint8
{
	RandomForest UMETA(DisplayName="Random Forest (rf)"),
	Rule         UMETA(DisplayName="Rule-based (rule)"),
	Hybrid       UMETA(DisplayName="Hybrid: RF + rules (hybrid)")
};

UENUM(BlueprintType)
enum class EGuidanceLostnessAlgorithm : uint8
{
	GoalProgress UMETA(DisplayName="Goal progress (goal_progress)"),
	MockWeighted UMETA(DisplayName="Mock weighted (mock_weighted)")
};

UCLASS(config=Game, defaultconfig, meta=(DisplayName="Guidance Models"))
class KHUGENG_API UGuidanceModelSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UGuidanceModelSettings();

	/** Intent 판정 모델. 서버 환경변수 INTENT_MODEL로 전달된다. */
	UPROPERTY(Config, EditAnywhere, Category="Intent")
	EGuidanceIntentModel IntentModel = EGuidanceIntentModel::RandomForest;

	/** Lostness 계산 알고리즘. 서버 환경변수 LOSTNESS_ALGORITHM으로 전달된다. */
	UPROPERTY(Config, EditAnywhere, Category="Lostness")
	EGuidanceLostnessAlgorithm LostnessAlgorithm = EGuidanceLostnessAlgorithm::GoalProgress;

	FString GetIntentModelEnvValue() const;
	FString GetLostnessAlgorithmEnvValue() const;
};
