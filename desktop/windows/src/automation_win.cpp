#include "contour/ui.hpp"
#include <ole2.h>
#include <uiautomation.h>
#include <atomic>
#include <new>
#include <string>
namespace contour {
namespace {
class ButtonProvider final : public IRawElementProviderSimple,public IInvokeProvider {
    std::atomic<ULONG> refs_{1};
    HWND hwnd_;
public:
    explicit ButtonProvider(HWND hwnd):hwnd_(hwnd){}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid,void** out) override {
        if(!out)return E_POINTER;*out=nullptr;
        if(iid==__uuidof(IUnknown)||iid==__uuidof(IRawElementProviderSimple))*out=static_cast<IRawElementProviderSimple*>(this);
        else if(iid==__uuidof(IInvokeProvider))*out=static_cast<IInvokeProvider*>(this);else return E_NOINTERFACE;
        AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override{return ++refs_;}
    ULONG STDMETHODCALLTYPE Release() override{auto n=--refs_;if(!n)delete this;return n;}
    HRESULT STDMETHODCALLTYPE get_ProviderOptions(ProviderOptions* options) override {
        if(!options)return E_POINTER;*options=ProviderOptions_ServerSideProvider;return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPatternProvider(PATTERNID id,IUnknown** out) override {
        if(!out)return E_POINTER;*out=nullptr;if(id==UIA_InvokePatternId) { *out=static_cast<IInvokeProvider*>(this);AddRef();}return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPropertyValue(PROPERTYID id,VARIANT* out) override {
        if(!out)return E_POINTER;VariantInit(out);if(!IsWindow(hwnd_))return UIA_E_ELEMENTNOTAVAILABLE;
        switch(id) {
        case UIA_ControlTypePropertyId:out->vt=VT_I4;out->lVal=UIA_ButtonControlTypeId;break;
        case UIA_NamePropertyId:{int n=GetWindowTextLengthW(hwnd_);std::wstring name(static_cast<std::size_t>(n)+1,0);GetWindowTextW(hwnd_,name.data(),n+1);
            out->vt=VT_BSTR;out->bstrVal=SysAllocStringLen(name.data(),static_cast<UINT>(n));break;}
        case UIA_IsEnabledPropertyId:out->vt=VT_BOOL;out->boolVal=IsWindowEnabled(hwnd_)?VARIANT_TRUE:VARIANT_FALSE;break;
        case UIA_IsKeyboardFocusablePropertyId:out->vt=VT_BOOL;out->boolVal=VARIANT_TRUE;break;
        case UIA_HasKeyboardFocusPropertyId:out->vt=VT_BOOL;out->boolVal=GetFocus()==hwnd_?VARIANT_TRUE:VARIANT_FALSE;break;
        case UIA_AutomationIdPropertyId:{auto s=L"contour-"+std::to_wstring(GetDlgCtrlID(hwnd_));out->vt=VT_BSTR;out->bstrVal=SysAllocString(s.c_str());break;}
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_HostRawElementProvider(IRawElementProviderSimple** out) override {
        if(!IsWindow(hwnd_))return UIA_E_ELEMENTNOTAVAILABLE;return UiaHostProviderFromHwnd(hwnd_,out);
    }
    HRESULT STDMETHODCALLTYPE Invoke() override {
        if(!IsWindow(hwnd_))return UIA_E_ELEMENTNOTAVAILABLE;
        if(!IsWindowEnabled(hwnd_))return UIA_E_ELEMENTNOTENABLED;
        return PostMessageW(hwnd_,BM_CLICK,0,0)?S_OK:E_FAIL;
    }
};
}
LRESULT automation_object(HWND hwnd,WPARAM wp,LPARAM lp) {
    auto* provider=new(std::nothrow) ButtonProvider(hwnd);if(!provider)return 0;
    auto result=UiaReturnRawElementProvider(hwnd,wp,lp,provider);provider->Release();return result;
}
void automation_focus(HWND hwnd) {
    auto* p=new(std::nothrow) ButtonProvider(hwnd);if(p){UiaRaiseAutomationEvent(p,UIA_AutomationFocusChangedEventId);p->Release();}
}
}
