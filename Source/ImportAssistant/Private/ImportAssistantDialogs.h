#pragma once
#include "CoreMinimal.h"

namespace ImportAssistant
{
enum class EImportDialogChoice : uint8 { Cancel, Confirm, Checkout, Discard };
EImportDialogChoice ShowImportActionDialog(const FString& Title, const FString& Details, const FString& ConfirmLabel,
    bool bAllowCheckout = false, bool bAllowDiscard = false);
}
