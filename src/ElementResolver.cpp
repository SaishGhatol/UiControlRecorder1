#define NOMINMAX
#include "ElementResolver.h"
#include "WinHelpers.h"
#include "UiaUtils.h"

#include <uiautomation.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <sstream>

using Microsoft::WRL::ComPtr;

static constexpr int ELEMENT_IMAGE_PAD = 6;

namespace {

std::wstring ToLowerCopy(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t ch) {
        return static_cast<wchar_t>(towlower(ch));
    });
    return s;
}

bool EqualsIgnoreCase(const std::wstring& a, const std::wstring& b) {
    return ToLowerCopy(a) == ToLowerCopy(b);
}

bool ContainsIgnoreCase(const std::wstring& haystack, const std::wstring& needle) {
    if (needle.empty()) return true;
    return ToLowerCopy(haystack).find(ToLowerCopy(needle)) != std::wstring::npos;
}

bool GetElementStringProp(IUIAutomationElement* el, std::wstring& out, HRESULT (STDMETHODCALLTYPE IUIAutomationElement::*getter)(BSTR*)) {
    out.clear();
    if (!el) return false;
    BSTR b = nullptr;
    if (FAILED((el->*getter)(&b))) return false;
    if (!b) return true;
    out.assign(b, SysStringLen(b));
    SysFreeString(b);
    return true;
}

bool ValidateElementIdentity(IUIAutomationElement* el, const Locator& loc, double* scoreOut = nullptr) {
    if (!el) return false;
    double score = 0.0;
    double expected = 0.0;

    std::wstring cur;
    if (!loc.automationId.empty()) {
        expected += 4.0;
        if (!GetElementStringProp(el, cur, &IUIAutomationElement::get_CurrentAutomationId)) return false;
        if (cur.empty() || !EqualsIgnoreCase(cur, loc.automationId)) return false;
        score += 4.0;
    }
    if (!loc.name.empty()) {
        expected += 2.0;
        if (!GetElementStringProp(el, cur, &IUIAutomationElement::get_CurrentName)) return false;
        if (cur.empty()) return false;
        if (EqualsIgnoreCase(cur, loc.name)) score += 2.0;
        else if (ContainsIgnoreCase(cur, loc.name) || ContainsIgnoreCase(loc.name, cur)) score += 1.2;
        else return false;
    }
    if (!loc.className.empty()) {
        expected += 1.0;
        if (!GetElementStringProp(el, cur, &IUIAutomationElement::get_CurrentClassName)) return false;
        if (!cur.empty() && EqualsIgnoreCase(cur, loc.className)) score += 1.0;
    }
    if (!loc.controlType.empty()) {
        expected += 1.0;
        CONTROLTYPEID ct = 0;
        if (FAILED(el->get_CurrentControlType(&ct))) return false;
        const auto typeName = ControlTypeToString(ct);
        if (!typeName.empty() && EqualsIgnoreCase(typeName, loc.controlType)) score += 1.0;
        else if (!typeName.empty()) return false;
    }

    if (scoreOut) *scoreOut = (expected > 0.0) ? (score / expected) : 0.5;
    return true;
}

}


ElementResolver::ElementResolver(UiaContext& uia) : uia_(uia) {}

bool ElementResolver::MatchWindow(const Locator& loc, HWND hwnd) const {
    if (!IsWindow(hwnd) || !IsWindowVisible(hwnd)) return false;

    if (loc.pid != 0) {
        DWORD wnPid = 0;
        GetWindowThreadProcessId(hwnd, &wnPid);
        if (wnPid != loc.pid) return false;
    }

    if (!loc.processName.empty()) {
        if (_wcsicmp(GetProcessName(hwnd).c_str(), loc.processName.c_str()) != 0)
            return false;
    }
    if (!loc.windowClass.empty() && GetClassNameString(hwnd) != loc.windowClass)
        return false;

    if (!loc.windowTitle.empty()) {
        auto lc = [](std::wstring s) {
            std::transform(s.begin(), s.end(), s.begin(), ::towlower);
            return s;
        };
        const auto lt = lc(GetWindowTextString(hwnd));
        const auto ll = lc(loc.windowTitle);
        if (lt != ll &&
            lt.find(ll) == std::wstring::npos &&
            ll.find(lt) == std::wstring::npos)
            return false;
    }
    return true;
}

bool ElementResolver::FindWindow(const Locator& loc, HWND& outHwnd) const {
    struct Ctx { const ElementResolver* self; const Locator* loc; HWND found{}; };
    Ctx ctx{ this, &loc };
    EnumWindows([](HWND hwnd, LPARAM lp) -> BOOL {
        auto* c = reinterpret_cast<Ctx*>(lp);
        if (c->self->MatchWindow(*c->loc, hwnd)) { c->found = hwnd; return FALSE; }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));
    outHwnd = ctx.found;
    return outHwnd != nullptr;
}

POINT ElementResolver::BuildAnchorPoint(const RECT& rc, const Locator& loc) const {
    RECT n = NormalizeRect(rc);
    const int w = n.right - n.left;
    const int h = n.bottom - n.top;
    if (w <= 0 || h <= 0) return RectCenter(n);
    const double ax = std::max(0.0, std::min(1.0, loc.clickAnchorX));
    const double ay = std::max(0.0, std::min(1.0, loc.clickAnchorY));
    return POINT{
        n.left + static_cast<LONG>(w * ax),
        n.top  + static_cast<LONG>(h * ay)
    };
}

ComPtr<IUIAutomationElement>
ElementResolver::NavigateXPath(HWND hwnd, const std::wstring& xPath) const {
    if (!uia_.Get() || xPath.empty()) return nullptr;

    ComPtr<IUIAutomationElement> root;
    if (FAILED(uia_.Get()->ElementFromHandle(hwnd, root.GetAddressOf())) || !root)
        return nullptr;

    std::vector<std::array<std::wstring, 3>> steps;
    std::wistringstream ss(xPath);
    std::wstring node;
    while (std::getline(ss, node, L'|')) {
        std::array<std::wstring, 3> parts{ L"", L"", L"" };
        size_t t1 = node.find(L'\t');
        if (t1 != std::wstring::npos) {
            parts[0] = node.substr(0, t1);
            size_t t2 = node.find(L'\t', t1 + 1);
            if (t2 != std::wstring::npos) {
                parts[1] = node.substr(t1 + 1, t2 - t1 - 1);
                parts[2] = node.substr(t2 + 1);
            } else {
                parts[1] = node.substr(t1 + 1);
            }
        } else {
            parts[0] = node;
        }
        steps.push_back(parts);
    }
    if (steps.empty()) return nullptr;

    size_t startIdx = 0;
    if (!steps.empty() && steps[0][0] == L"Window") startIdx = 1;
    ComPtr<IUIAutomationElement> current = root;

    auto MakeCond = [&](PROPERTYID pid,
                        const std::wstring& val) -> ComPtr<IUIAutomationCondition> {
        VARIANT v{};
        v.vt = VT_BSTR;
        v.bstrVal = SysAllocString(val.c_str());
        ComPtr<IUIAutomationCondition> c;
        uia_.Get()->CreatePropertyCondition(pid, v, c.GetAddressOf());
        VariantClear(&v);
        return c;
    };

    for (size_t i = startIdx; i < steps.size(); ++i) {
        const auto& ct  = steps[i][0];
        const auto& aid = steps[i][1];
        const auto& nm  = steps[i][2];

        ComPtr<IUIAutomationCondition> cond;
        if (!aid.empty()) cond = MakeCond(UIA_AutomationIdPropertyId, aid);
        else if (!nm.empty()) cond = MakeCond(UIA_NamePropertyId, nm);

        if (!cond) {
            if (!ct.empty()) {
                ComPtr<IUIAutomationCondition> trueCond;
                uia_.Get()->CreateTrueCondition(trueCond.GetAddressOf());
                if (trueCond) {
                    ComPtr<IUIAutomationElementArray> children;
                    if (SUCCEEDED(current->FindAll(TreeScope_Children, trueCond.Get(),
                                                   children.GetAddressOf())) && children) {
                        int count = 0; children->get_Length(&count);
                        for (int k = 0; k < count; ++k) {
                            ComPtr<IUIAutomationElement> child;
                            if (FAILED(children->GetElement(k, child.GetAddressOf()))) continue;
                            CONTROLTYPEID ctid = 0;
                            child->get_CurrentControlType(&ctid);
                            if (ControlTypeToString(ctid) == ct) {
                                current = child;
                                goto next_step;
                            }
                        }
                    }
                }
            }
            return nullptr;
        }

        {
            ComPtr<IUIAutomationElement> found;
            if (FAILED(current->FindFirst(TreeScope_Descendants, cond.Get(),
                                          found.GetAddressOf())) || !found)
                return nullptr;
            current = found;
        }
next_step:;
    }

    return current;
}

ComPtr<IUIAutomationElement>
ElementResolver::FindElementByIdentity(HWND hwnd, const Locator& loc) const {
    if (!uia_.Get()) return nullptr;
    if (loc.automationId.empty() && loc.name.empty() && loc.className.empty() && loc.controlType.empty())
        return nullptr;

    ComPtr<IUIAutomationElement> root;
    if (FAILED(uia_.Get()->ElementFromHandle(hwnd, root.GetAddressOf())) || !root)
        return nullptr;

    auto MakeStringCond = [&](PROPERTYID pid,
                              const std::wstring& val) -> ComPtr<IUIAutomationCondition> {
        VARIANT v{};
        v.vt = VT_BSTR;
        v.bstrVal = SysAllocString(val.c_str());
        ComPtr<IUIAutomationCondition> c;
        uia_.Get()->CreatePropertyCondition(pid, v, c.GetAddressOf());
        VariantClear(&v);
        return c;
    };

    auto FindByCond = [&](IUIAutomationCondition* cond) -> ComPtr<IUIAutomationElement> {
        if (!cond) return nullptr;
        ComPtr<IUIAutomationElement> el;
        if (SUCCEEDED(root->FindFirst(TreeScope_Descendants, cond, el.GetAddressOf())) && el) {
            double score = 0.0;
            if (ValidateElementIdentity(el.Get(), loc, &score)) return el;
        }
        return nullptr;
    };

    if (!loc.automationId.empty()) {
        auto cond = MakeStringCond(UIA_AutomationIdPropertyId, loc.automationId);
        if (auto el = FindByCond(cond.Get())) return el;
    }

    if (!loc.name.empty()) {
        auto cond = MakeStringCond(UIA_NamePropertyId, loc.name);
        if (auto el = FindByCond(cond.Get())) return el;
    }

    if (!loc.className.empty()) {
        auto cond = MakeStringCond(UIA_ClassNamePropertyId, loc.className);
        if (auto el = FindByCond(cond.Get())) return el;
    }

    ComPtr<IUIAutomationCondition> trueCond;
    uia_.Get()->CreateTrueCondition(trueCond.GetAddressOf());
    if (!trueCond) return nullptr;

    ComPtr<IUIAutomationElementArray> all;
    if (FAILED(root->FindAll(TreeScope_Descendants, trueCond.Get(), all.GetAddressOf())) || !all)
        return nullptr;

    int count = 0;
    all->get_Length(&count);
    double bestScore = -1.0;
    ComPtr<IUIAutomationElement> best;

    for (int i = 0; i < count; ++i) {
        ComPtr<IUIAutomationElement> el;
        if (FAILED(all->GetElement(i, el.GetAddressOf())) || !el) continue;
        double score = 0.0;
        if (!ValidateElementIdentity(el.Get(), loc, &score)) continue;
        if (score > bestScore) {
            RECT rc{};
            if (FAILED(el->get_CurrentBoundingRectangle(&rc)) || rc.right <= rc.left || rc.bottom <= rc.top)
                continue;
            bestScore = score;
            best = el;
            if (score >= 0.999) break;
        }
    }

    return best;
}


bool ElementResolver::ResolveByXPath(const Locator& loc, HWND hwnd, ResolutionResult& out) const {
    if (loc.xPath.empty()) return false;
    auto el = NavigateXPath(hwnd, loc.xPath);
    if (!el) return false;
    RECT rc{};
    if (FAILED(el->get_CurrentBoundingRectangle(&rc))) return false;
    if (rc.right <= rc.left || rc.bottom <= rc.top) return false;

    out.ok = true;
    out.point = BuildAnchorPoint(rc, loc);
    out.resolvedRect = NormalizeRect(rc);
    out.strategy = L"xPath";
    out.detail = L"Resolved via recorded UIA path";
    out.confidence = 0.98;
    return true;
}

bool ElementResolver::ResolveByUia(const Locator& loc, HWND hwnd, ResolutionResult& out) const {
    auto el = FindElementByIdentity(hwnd, loc);
    if (!el) return false;
    RECT rc{};
    if (FAILED(el->get_CurrentBoundingRectangle(&rc))) return false;
    if (rc.right <= rc.left || rc.bottom <= rc.top) return false;

    out.ok = true;
    out.point = BuildAnchorPoint(rc, loc);
    out.resolvedRect = NormalizeRect(rc);
    out.strategy = L"UIA identity";
    out.detail = L"Resolved via AutomationId/Name";
    out.confidence = loc.automationId.empty() ? 0.90 : 0.95;
    return true;
}

bool ElementResolver::ResolveByRelativeRect(const Locator& loc, HWND hwnd, ResolutionResult& out) const {
    RECT wr{};
    if (!GetWindowRect(hwnd, &wr)) return false;

    RECT rr = loc.windowRelativeRect;
    if (rr.right <= rr.left || rr.bottom <= rr.top) return false;

    RECT resolved{};
    resolved.left   = wr.left + rr.left;
    resolved.top    = wr.top  + rr.top;
    resolved.right  = wr.left + rr.right;
    resolved.bottom = wr.top  + rr.bottom;

    const POINT guess = BuildAnchorPoint(resolved, loc);
    const bool hasId  = !loc.automationId.empty() || !loc.name.empty();

    if (!uia_.Get()) {
        if (!hasId) {
            out.ok = true; out.point = guess;
            out.resolvedRect = NormalizeRect(resolved);
            out.strategy = L"Relative rect";
            out.detail = L"Resolved by window-relative rectangle only";
            out.confidence = 0.80;
            return true;
        }
        return false;
    }

    ComPtr<IUIAutomationElement> el;
    const bool gotEl = SUCCEEDED(uia_.Get()->ElementFromPoint(guess, el.GetAddressOf())) && el;
    if (!gotEl) {
        if (!hasId) {
            out.ok = true; out.point = guess;
            out.resolvedRect = NormalizeRect(resolved);
            out.strategy = L"Relative rect";
            out.detail = L"Resolved by rectangle without UIA validation";
            out.confidence = 0.78;
            return true;
        }
        return false;
    }

    bool ok = true;
    if (!loc.name.empty()) {
        BSTR b = nullptr; std::wstring cur;
        if (SUCCEEDED(el->get_CurrentName(&b)) && b) { cur.assign(b, SysStringLen(b)); SysFreeString(b); }
        if (!cur.empty() && cur != loc.name) ok = false;
    }
    if (ok && !loc.automationId.empty()) {
        BSTR b = nullptr; std::wstring cur;
        if (SUCCEEDED(el->get_CurrentAutomationId(&b)) && b) { cur.assign(b, SysStringLen(b)); SysFreeString(b); }
        if (!cur.empty() && cur != loc.automationId) ok = false;
    }
    if (ok && !loc.controlType.empty()) {
        CONTROLTYPEID ct = 0;
        el->get_CurrentControlType(&ct);
        const auto cur = ControlTypeToString(ct);
        if (!cur.empty() && cur != loc.controlType) ok = false;
    }
    if (!ok) return false;

    RECT rc{};
    if (SUCCEEDED(el->get_CurrentBoundingRectangle(&rc)) && rc.right > rc.left && rc.bottom > rc.top) {
        out.ok = true; out.point = BuildAnchorPoint(rc, loc);
        out.resolvedRect = NormalizeRect(rc);
        out.strategy = L"Relative rect + UIA";
        out.detail = L"Resolved by geometry and validated via UIA";
        out.confidence = 0.86;
        return true;
    }

    out.ok = true; out.point = guess;
    out.resolvedRect = NormalizeRect(resolved);
    out.strategy = L"Relative rect";
    out.detail = L"Resolved by geometry; UIA validation succeeded but bounding rect unavailable";
    out.confidence = 0.82;
    return true;
}

bool ElementResolver::ResolveByOpenCv(const Locator& loc, HWND hwnd, ResolutionResult& out) const {
    const auto& tpl = !loc.elementImagePath.empty() ? loc.elementImagePath : loc.clickImagePath;
    if (tpl.empty()) return false;

    POINT topLeft{};
    bool matched = false;
    for (int attempt = 0; attempt < 3 && !matched; ++attempt) {
        if (attempt) SleepMs(160);
        matched = matcher_.FindOnWindow(hwnd, tpl, topLeft, 0.86);
    }
    if (!matched) return false;

    const int rectW = std::max<LONG>(1, loc.screenRect.right - loc.screenRect.left);
    const int rectH = std::max<LONG>(1, loc.screenRect.bottom - loc.screenRect.top);
    out.ok = true;
    out.point.x = topLeft.x + ELEMENT_IMAGE_PAD + loc.clickOffset.x;
    out.point.y = topLeft.y + ELEMENT_IMAGE_PAD + loc.clickOffset.y;
    out.resolvedRect = RECT{
        topLeft.x, topLeft.y,
        topLeft.x + rectW,
        topLeft.y + rectH
    };
    out.strategy = L"OpenCV";
    out.detail = L"Resolved by multi-scale template matching fallback";
    out.confidence = 0.78;
    return true;
}

bool ElementResolver::ResolveByClickPointWindow(const Locator& loc, HWND hwnd, ResolutionResult& out) const {
    if (loc.clickPointWindow.x == 0 && loc.clickPointWindow.y == 0) return false;
    RECT wr{};
    if (!GetWindowRect(hwnd, &wr)) return false;
    POINT pt{};
    pt.x = wr.left + loc.clickPointWindow.x;
    pt.y = wr.top  + loc.clickPointWindow.y;
    if (pt.x < wr.left || pt.x >= wr.right || pt.y < wr.top || pt.y >= wr.bottom)
        return false;
    out.ok = true; out.point = pt;
    out.resolvedRect = NormalizeRect(wr);
    out.strategy = L"Window-relative point";
    out.detail = L"Resolved by recorded click point relative to window origin";
    out.confidence = 0.60;
    return true;
}

ResolutionResult ElementResolver::ResolveClickPointDetailed(const Locator& loc, HWND hwndHint) const {
    ResolutionResult result{};
    HWND hwnd = hwndHint;
    if (!hwnd || !IsWindow(hwnd)) {
        if (!FindWindow(loc, hwnd)) { result.detail = L"Window not found"; return result; }
    }

    if (ResolveByXPath(loc, hwnd, result))           return result;
    if (ResolveByUia(loc, hwnd, result))             return result;
    if (ResolveByRelativeRect(loc, hwnd, result))    return result;
    if (ResolveByOpenCv(loc, hwnd, result))          return result;
    if (ResolveByClickPointWindow(loc, hwnd, result))return result;

    SleepMs(400);
    if (ResolveByXPath(loc, hwnd, result))           return result;
    if (ResolveByUia(loc, hwnd, result))             return result;
    if (ResolveByRelativeRect(loc, hwnd, result))    return result;
    if (ResolveByOpenCv(loc, hwnd, result))          return result;
    if (ResolveByClickPointWindow(loc, hwnd, result))return result;

    result.detail = L"All resolution strategies failed";
    return result;
}

bool ElementResolver::ResolveClickPoint(const Locator& loc, POINT& outPt, HWND hwndHint) const {
    auto rr = ResolveClickPointDetailed(loc, hwndHint);
    if (!rr.ok) return false;
    outPt = rr.point;
    return true;
}

bool ElementResolver::TryActivate(const Locator& loc, HWND hwnd) const {
    ComPtr<IUIAutomationElement> el = NavigateXPath(hwnd, loc.xPath);
    if (!el) el = FindElementByIdentity(hwnd, loc);
    if (!el) return false;

    {
        ComPtr<IUnknown> unk;
        if (SUCCEEDED(el->GetCurrentPattern(UIA_InvokePatternId, unk.GetAddressOf())) && unk) {
            ComPtr<IUIAutomationInvokePattern> p;
            if (SUCCEEDED(unk.As(&p)) && p && SUCCEEDED(p->Invoke())) return true;
        }
    }
    {
        ComPtr<IUnknown> unk;
        if (SUCCEEDED(el->GetCurrentPattern(UIA_TogglePatternId, unk.GetAddressOf())) && unk) {
            ComPtr<IUIAutomationTogglePattern> p;
            if (SUCCEEDED(unk.As(&p)) && p && SUCCEEDED(p->Toggle())) return true;
        }
    }
    {
        ComPtr<IUnknown> unk;
        if (SUCCEEDED(el->GetCurrentPattern(UIA_SelectionItemPatternId, unk.GetAddressOf())) && unk) {
            ComPtr<IUIAutomationSelectionItemPattern> p;
            if (SUCCEEDED(unk.As(&p)) && p && SUCCEEDED(p->Select())) return true;
        }
    }
    {
        ComPtr<IUnknown> unk;
        if (SUCCEEDED(el->GetCurrentPattern(UIA_ExpandCollapsePatternId, unk.GetAddressOf())) && unk) {
            ComPtr<IUIAutomationExpandCollapsePattern> p;
            if (SUCCEEDED(unk.As(&p)) && p) {
                ExpandCollapseState state = ExpandCollapseState_Collapsed;
                p->get_CurrentExpandCollapseState(&state);
                if (state == ExpandCollapseState_Collapsed && SUCCEEDED(p->Expand()))   return true;
                if (state == ExpandCollapseState_Expanded  && SUCCEEDED(p->Collapse())) return true;
            }
        }
    }
    return false;
}
