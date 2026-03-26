#pragma once
#include "Model.h"
#include "UiaContext.h"
#include <string>
#include <uiautomation.h>
#include <wrl/client.h>

std::wstring GetElementCurrentString(BSTR bstr);
std::wstring ControlTypeToString(LONG ct);

bool BuildLocatorFromPoint(UiaContext& ctx, POINT pt, Locator& out);
bool BuildHoverLocatorFromPoint(UiaContext& ctx, POINT pt, Locator& out);
