#pragma once

#include "Interfaces/IEditorMainFrameProvider.h"

class SImportAssistantWindow;

namespace ImportAssistant
{
class FImportStandaloneHost : public IEditorMainFrameProvider
{
public:
    FImportStandaloneHost();
    ~FImportStandaloneHost();
    virtual bool IsRequestingMainFrameControl() const override { return true; }
    virtual FMainFrameWindowOverrides GetDesiredWindowConfiguration() const override;
    virtual TSharedRef<SWidget> CreateMainFrameContentWidget() const override;
private:
#if WITH_DEV_AUTOMATION_TESTS
    friend class FImportStandaloneLifetimeTest;
#endif
    void OnMainFrameCreated(TSharedPtr<SWindow> Window, bool bOverride);
    void OnWindowClosed(const TSharedRef<SWindow>& Window);
    void ReleaseContent();
    void RequestClose(const TSharedRef<SWindow>& Window);
    mutable TSharedPtr<SImportAssistantWindow> Content;
    TWeakPtr<SWindow> MainWindow;
    FDelegateHandle FrameCreated, StartupMap, WindowClosed;
    bool bClosing = false;
};
}
