#include "ImportAssistantDialogs.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/App.h"
#include "Widgets/SWindow.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SBox.h"

namespace ImportAssistant
{
EImportDialogChoice ShowImportActionDialog(const FString& Title, const FString& Details, const FString& ConfirmLabel,
    bool bAllowCheckout, bool bAllowDiscard)
{
    if (FApp::IsUnattended()) { return EImportDialogChoice::Cancel; }
    EImportDialogChoice Choice = EImportDialogChoice::Cancel;
    TSharedRef<SWindow> Window = SNew(SWindow).Title(FText::FromString(Title)).ClientSize(FVector2D(950, 650)).SupportsMaximize(false).SupportsMinimize(false);
    TSharedRef<SHorizontalBox> Buttons = SNew(SHorizontalBox);
    auto AddButton = [&](const FString& Label, EImportDialogChoice Value)
    {
        Buttons->AddSlot().AutoWidth().Padding(6, 0)
        [SNew(SButton).Text(FText::FromString(Label)).OnClicked_Lambda([&Choice, Weak = TWeakPtr<SWindow>(Window), Value]
            { Choice = Value; Weak.Pin()->RequestDestroyWindow(); return FReply::Handled(); })];
    };
    if (!ConfirmLabel.IsEmpty()) { AddButton(ConfirmLabel, EImportDialogChoice::Confirm); }
    if (bAllowCheckout) { AddButton(TEXT("签出清单文件"), EImportDialogChoice::Checkout); }
    if (bAllowDiscard) { AddButton(TEXT("丢弃后退出"), EImportDialogChoice::Discard); }
    AddButton(TEXT("取消"), EImportDialogChoice::Cancel);
    Window->SetContent(SNew(SBox).Padding(12)
        [SNew(SVerticalBox)
        + SVerticalBox::Slot().FillHeight(1)[SNew(SMultiLineEditableTextBox).Text(FText::FromString(Details)).IsReadOnly(true)]
        + SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 0).HAlign(HAlign_Right)[Buttons]]);
    FSlateApplication::Get().AddModalWindow(Window, FSlateApplication::Get().GetActiveTopLevelWindow());
    return Choice;
}
}
