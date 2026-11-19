#include "ImportAssistantNewImport.h"

#include "ContentBrowserModule.h"
#include "Framework/Application/SlateApplication.h"
#include "IContentBrowserSingleton.h"
#include "IDetailsView.h"
#include "ImportAssistantSession.h"
#include "InterchangeGenericAnimationPipeline.h"
#include "InterchangeGenericMeshPipeline.h"
#include "Misc/PackageName.h"
#include "PropertyEditorModule.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace ImportAssistant
{
class SNewImportWindow : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SNewImportWindow) {}
        SLATE_ARGUMENT(TSharedPtr<FNewImportJob>, Job)
        SLATE_ARGUMENT(TWeakPtr<SWindow>, Window)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args)
    {
        Job = Args._Job;
        Window = Args._Window;
        FModuleManager::LoadModuleChecked<IModuleInterface>(TEXT("InterchangeEditorPipelines"));
        FDetailsViewArgs DetailsArgs;
        DetailsArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
        DetailsArgs.bShowPropertyMatrixButton = false;
        DetailsArgs.bShowSectionSelector = true;
        Details = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor")).CreateDetailView(DetailsArgs);
        Details->SetObject(Job->GetPipeline());
        Details->GetIsPropertyVisibleDelegate().BindLambda([](const FPropertyAndParent& Property)
        {
            const FName Name = Property.Property.GetFName();
            return !Property.Property.HasMetaData(TEXT("PipelineInternalEditionData")) && Name != TEXT("bImportStaticMeshes") &&
                Name != TEXT("bImportSkeletalMeshes") && Name != TEXT("bImportAnimations") && Name != TEXT("bImportOnlyAnimations") && Name != TEXT("bTryAutoSelectSkeleton");
        });
        Details->OnFinishedChangingProperties().AddSP(this, &SNewImportWindow::SettingsChanged);
        auto* Pipeline = Job->GetPipeline();
        Pipeline->CommonSkeletalMeshesAndAnimationsProperties->bTryAutoSelectSkeleton = false;
        Message = TEXT("勾选要导入的内容，配置官方参数后生成资产清单。Skeleton 为 None 时随 SkeletalMesh 新建；名称在清单中填写。");
        ChildSlot
        [
            SNew(SBox).Padding(12)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
                [SNew(STextBlock).Text(FText::FromString(Job->GetFilename())).AutoWrapText(true)]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
                [
                    SNew(SHorizontalBox).IsEnabled_Lambda([this] { return CanEdit(); })
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)
                    [SNew(STextBlock).Text(FText::FromString(TEXT("保存目录")))]
                    + SHorizontalBox::Slot().FillWidth(1)
                    [SNew(SEditableTextBox).Text_Lambda([this] { return FText::FromString(Job->Destination); })
                        .OnTextChanged_Lambda([this](const FText& Text) { Job->Destination = Text.ToString(); Job->InvalidatePreview(); })]
                    + SHorizontalBox::Slot().AutoWidth().Padding(8, 0)
                    [SNew(SComboButton).ButtonContent()[SNew(STextBlock).Text(FText::FromString(TEXT("选择目录…")))]
                        .OnGetMenuContent_Lambda([this]
                        {
                            FPathPickerConfig Config;
                            Config.DefaultPath = Job->Destination;
                            Config.OnPathSelected = FOnPathSelected::CreateLambda([this](const FString& Path)
                            {
                                Job->Destination = Path; Job->InvalidatePreview(); FSlateApplication::Get().DismissAllMenus();
                            });
                            return SNew(SBox).WidthOverride(360).HeightOverride(420)
                                [FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser")).Get().CreatePathPicker(Config)];
                        })]
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
                [
                    SNew(SHorizontalBox).IsEnabled_Lambda([this] { return CanEdit(); })
                    + SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 20, 0)[TypeCheck(TEXT("StaticMesh（静态网格）"), 0)]
                    + SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 20, 0)[TypeCheck(TEXT("SkeletalMesh（骨骼网格）"), 1)]
                    + SHorizontalBox::Slot().AutoWidth()[TypeCheck(TEXT("AnimSequence（动画）"), 2)]
                ]
                + SVerticalBox::Slot().FillHeight(1)
                [
                    SNew(SSplitter)
                    + SSplitter::Slot().Value(0.52f)
                    [SNew(SBox).IsEnabled_Lambda([this] { return CanEdit(); })[Details.ToSharedRef()]]
                    + SSplitter::Slot().Value(0.48f)
                    [
                        SNew(SVerticalBox)
                        + SVerticalBox::Slot().AutoHeight().Padding(8)
                        [SNew(STextBlock).Text(FText::FromString(TEXT("将创建的资产（名称不含 .uasset）")))]
                        + SVerticalBox::Slot().FillHeight(1)
                        [SAssignNew(TargetList, SScrollBox).IsEnabled_Lambda([this] { return CanEdit() && Job->HasPreview(); })]
                    ]
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 8)
                [SNew(SBox).HeightOverride(110)
                    [SNew(SMultiLineEditableTextBox).IsReadOnly(true).Text_Lambda([this] { return FText::FromString(Message); })]]
                + SVerticalBox::Slot().AutoHeight()
                [SNew(SProgressBar).Visibility_Lambda([this] { return Job->IsRunning() ? EVisibility::Visible : EVisibility::Collapsed; })]
                + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right).Padding(0, 8, 0, 0)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().Padding(6, 0)
                    [SNew(SButton).Text(FText::FromString(TEXT("生成资产清单"))).IsEnabled_Lambda([this] { return CanEdit(); })
                        .OnClicked_Lambda([this]
                        {
                            Job->Preview(Message); RebuildTargets(); Details->ForceRefresh(); return FReply::Handled();
                        })]
                    + SHorizontalBox::Slot().AutoWidth().Padding(6, 0)
                    [SNew(SButton).Text(FText::FromString(TEXT("导入"))).IsEnabled_Lambda([this] { return CanEdit() && Job->HasPreview(); })
                        .OnClicked_Lambda([this] { Job->Start(Message); return FReply::Handled(); })]
                    + SHorizontalBox::Slot().AutoWidth().Padding(6, 0)
                    [SNew(SButton).Text_Lambda([this] { return FText::FromString(Job->HasImported() ? TEXT("关闭") : TEXT("取消")); })
                        .IsEnabled_Lambda([this] { return !Job->IsRunning(); })
                        .OnClicked_Lambda([this] { Window.Pin()->RequestDestroyWindow(); return FReply::Handled(); })]
                ]
            ]
        ];
    }

    virtual void Tick(const FGeometry& Geometry, double Time, float Delta) override
    {
        SCompoundWidget::Tick(Geometry, Time, Delta);
        Job->Poll(Message);
    }

private:
    bool CanEdit() const { return !Job->IsRunning() && !Job->HasImported(); }
    void SettingsChanged(const FPropertyChangedEvent& Event)
    {
        Job->InvalidatePreview();
        if (Job->GetPipeline()->IsPropertyChangeNeedRefresh(Event)) { Details->ForceRefresh(); }
    }
    TSharedRef<SWidget> TypeCheck(const TCHAR* Label, int32 Type)
    {
        return SNew(SCheckBox)
            .IsChecked_Lambda([this, Type]
            {
                auto* P = Job->GetPipeline();
                const bool bEnabled = Type == 0 ? P->MeshPipeline->bImportStaticMeshes : Type == 1 ?
                    P->MeshPipeline->bImportSkeletalMeshes : P->AnimationPipeline->bImportAnimations;
                return bEnabled ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
            })
            .OnCheckStateChanged_Lambda([this, Type](ECheckBoxState State)
            {
                auto* P = Job->GetPipeline();
                const bool bEnabled = State == ECheckBoxState::Checked;
                if (Type == 0) { P->MeshPipeline->bImportStaticMeshes = bEnabled; }
                else if (Type == 1) { P->MeshPipeline->bImportSkeletalMeshes = bEnabled; }
                else { P->AnimationPipeline->bImportAnimations = bEnabled; }
                P->CommonSkeletalMeshesAndAnimationsProperties->bImportOnlyAnimations =
                    !P->MeshPipeline->bImportStaticMeshes && !P->MeshPipeline->bImportSkeletalMeshes && P->AnimationPipeline->bImportAnimations;
                Job->InvalidatePreview(); Details->ForceRefresh();
            })
            [SNew(STextBlock).Text(FText::FromString(Label))];
    }
    void RebuildTargets()
    {
        TargetList->ClearChildren();
        for (int32 Index = 0; Index < Job->Targets.Num(); ++Index)
        {
            const auto& Target = Job->Targets[Index];
            TargetList->AddSlot().Padding(8, 4)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight()
                [SNew(STextBlock).Text(FText::FromString(FPackageName::ObjectPathToObjectName(Target.ClassPath)))
                    .ToolTipText(FText::FromString(Target.NodeUid))]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 3)
                [SNew(SEditableTextBox).Text(FText::FromString(Target.AssetName))
                    .OnTextChanged_Lambda([this, Index](const FText& Text) { Job->Targets[Index].AssetName = Text.ToString(); })]
                + SVerticalBox::Slot().AutoHeight()
                [SNew(SEditableTextBox).Text(FText::FromString(Target.SubPath)).HintText(FText::FromString(TEXT("子目录（可留空）")))
                    .OnTextChanged_Lambda([this, Index](const FText& Text) { Job->Targets[Index].SubPath = Text.ToString(); })]
            ];
        }
    }
    TSharedPtr<FNewImportJob> Job;
    TWeakPtr<SWindow> Window;
    TSharedPtr<IDetailsView> Details;
    TSharedPtr<SScrollBox> TargetList;
    FString Message;
};

TSharedRef<SWidget> CreateNewImportWidget(TSharedRef<FNewImportJob> Job, TSharedRef<SWindow> Window)
{
    return SNew(SNewImportWindow).Job(Job).Window(Window);
}

TSharedPtr<SWindow> ShowNewImportDialog(TSharedRef<FNewImportJob> Job, FSimpleDelegate OnClosed)
{
    if (!FSlateApplication::Get().CanAddModalWindow()) { return nullptr; }
    auto Window = SNew(SWindow).Title(FText::FromString(TEXT("新增 FBX 资产"))).ClientSize(FVector2D(1120, 780)).SupportsMinimize(false);
    Window->SetRequestDestroyWindowOverride(FRequestDestroyWindowOverride::CreateLambda([Job](const TSharedRef<SWindow>& Closing)
    {
        if (!Job->IsRunning()) { FSlateApplication::Get().RequestDestroyWindow(Closing); }
    }));
    Window->SetContent(CreateNewImportWidget(Job, Window));
    Window->GetOnWindowClosedEvent().AddLambda([OnClosed](const TSharedRef<SWindow>& Closed)
    {
        Closed->SetContent(SNullWidget::NullWidget);
        Closed->SetRequestDestroyWindowOverride(FRequestDestroyWindowOverride());
        OnClosed.ExecuteIfBound();
    });
    // 非阻塞模态窗口保持其他窗口不可操作，同时让引擎 Tick 推进 Interchange 任务。
    FSlateApplication::Get().AddModalWindow(Window, FSlateApplication::Get().GetActiveTopLevelWindow(), true);
    Window->ShowWindow();
    return Window;
}
}
