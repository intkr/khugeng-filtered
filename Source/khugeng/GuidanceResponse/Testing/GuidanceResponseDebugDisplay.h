#pragma once

#include "CoreMinimal.h"

struct FGuidanceTickResponse;

// Displays the validated response at the end of the network test path.
class FGuidanceResponseDebugDisplay
{
public:
	static FString FormatSnapshot(const FGuidanceTickResponse& Response);
	static void Show(const FString& Message);
	static void Clear();
};
