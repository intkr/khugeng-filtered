#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "QuestDirectionLibrary.generated.h"

/** Shared world compass convention for destination hints and the live camera compass. */
UCLASS()
class KHUGENG_API UQuestDirectionLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
public:
	/** NorthYawDegrees=0 means +X north and +Y east. Each sector is 45 degrees. */
	UFUNCTION(BlueprintPure, Category="Quest|Direction")
	static FText CompassDirectionFromYaw(float WorldYawDegrees, float NorthYawDegrees = 0.f);

	/** Ignores elevation. Coincident horizontal locations return a nearby indication. */
	UFUNCTION(BlueprintPure, Category="Quest|Direction")
	static FText DirectionBetweenLocations(FVector From, FVector To, float NorthYawDegrees = 0.f);
};
