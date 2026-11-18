#include "ImportAssistantBatchResult.h"

namespace ImportAssistant
{
bool FUpdateBatchResult::HasStartedImport() const
{
    return Items.ContainsByPredicate([](const FUpdateItemResult& Item) { return Item.bStartedImport; });
}

bool FUpdateBatchResult::IsCompleteSuccess() const
{
    return !bCancelled && !Items.IsEmpty() && !Items.ContainsByPredicate([](const FUpdateItemResult& Item) { return Item.Outcome != EUpdateOutcome::Succeeded; });
}
}
