#include "UiaContext.h"

static const CLSID CLSID_CUIAutomation8_local = {
    0xe22ad333, 0xb25f, 0x460c,
    { 0x83, 0xd0, 0x0b, 0x09, 0x16, 0x91, 0x35, 0x44 }
};

UiaContext::~UiaContext() {
    automation2_.Reset();
    automation_.Reset();
    if (comInitialized_) { CoUninitialize(); comInitialized_ = false; }
}

bool UiaContext::Init() {
    if (automation_) return true;
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (SUCCEEDED(hr)) comInitialized_ = true;
    else if (hr != RPC_E_CHANGED_MODE) return false;

    hr = CoCreateInstance(CLSID_CUIAutomation8_local, nullptr,
                          CLSCTX_INPROC_SERVER,
                          IID_PPV_ARGS(automation2_.ReleaseAndGetAddressOf()));
    if (SUCCEEDED(hr) && automation2_) {
        hr = automation2_.As(&automation_);
        if (SUCCEEDED(hr) && automation_) return true;
        automation2_.Reset();
    }

    hr = CoCreateInstance(CLSID_CUIAutomation, nullptr,
                          CLSCTX_INPROC_SERVER,
                          IID_PPV_ARGS(automation_.ReleaseAndGetAddressOf()));
    if (FAILED(hr) || !automation_) {
        if (comInitialized_) { CoUninitialize(); comInitialized_ = false; }
        return false;
    }
    return true;
}
