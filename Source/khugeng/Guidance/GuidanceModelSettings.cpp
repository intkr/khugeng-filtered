// Fill out your copyright notice in the Description page of Project Settings.

#include "Guidance/GuidanceModelSettings.h"

UGuidanceModelSettings::UGuidanceModelSettings()
{
	CategoryName = TEXT("Plugins");
	SectionName = TEXT("Guidance Models");
}

FString UGuidanceModelSettings::GetIntentModelEnvValue() const
{
	switch (IntentModel)
	{
	case EGuidanceIntentModel::Rule:   return TEXT("rule");
	case EGuidanceIntentModel::Hybrid: return TEXT("hybrid");
	case EGuidanceIntentModel::RandomForest:
	default:                           return TEXT("rf");
	}
}

FString UGuidanceModelSettings::GetLostnessAlgorithmEnvValue() const
{
	switch (LostnessAlgorithm)
	{
	case EGuidanceLostnessAlgorithm::MockWeighted: return TEXT("mock_weighted");
	case EGuidanceLostnessAlgorithm::GoalProgress: return TEXT("goal_progress");
	case EGuidanceLostnessAlgorithm::Hybrid: return TEXT("hybrid");
	case EGuidanceLostnessAlgorithm::HybridPower: return TEXT("hybrid_power");
	case EGuidanceLostnessAlgorithm::LearnedWeighted: return TEXT("learned_weighted");
	case EGuidanceLostnessAlgorithm::DynamicWeighted: return TEXT("dynamic_weighted");
	case EGuidanceLostnessAlgorithm::Logistic: return TEXT("logistic");
	case EGuidanceLostnessAlgorithm::RandomForest: return TEXT("random_forest");
	case EGuidanceLostnessAlgorithm::LearnedTemporal: return TEXT("learned_temporal");
	case EGuidanceLostnessAlgorithm::HybridAccumulated:
	default: return TEXT("hybrid_accumulated");
	}
}
