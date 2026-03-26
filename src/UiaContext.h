#pragma once
#include <windows.h>
#include <uiautomation.h>
#include <wrl/client.h>

class UiaContext {
public:
    UiaContext() = default;
    ~UiaContext();

    bool Init();

    IUIAutomation*  Get()  const { return automation_.Get(); }
    IUIAutomation2* Get2() const { return automation2_.Get(); }

private:
    Microsoft::WRL::ComPtr<IUIAutomation>  automation_;
    Microsoft::WRL::ComPtr<IUIAutomation2> automation2_;
    bool comInitialized_ = false;
};
