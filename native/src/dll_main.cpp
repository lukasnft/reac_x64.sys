#include "reac_asio/asio_driver.hpp"

#ifdef _WIN32

#include <atomic>
#include <cstring>
#include <new>
#include <windows.h>

HMODULE g_reac_asio_module = nullptr;
static std::atomic<ULONG> g_dll_ref_count{0};

namespace {

constexpr const wchar_t* kAsioRegSubkey = L"SOFTWARE\\ASIO\\Roland REAC ASIO";
constexpr const wchar_t* kClsidString   = L"{4A8B9C10-5E2D-4C7A-9F11-88190000A510}";
constexpr const wchar_t* kDriverDesc    = L"Roland REAC ASIO";

class ReacClassFactory final : public IClassFactory {
public:
    ReacClassFactory() { g_dll_ref_count.fetch_add(1, std::memory_order_relaxed); }
    ~ReacClassFactory() { g_dll_ref_count.fetch_sub(1, std::memory_order_relaxed); }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IClassFactory) {
            *ppv = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return ref_count_.fetch_add(1, std::memory_order_relaxed) + 1;
    }

    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG c = ref_count_.fetch_sub(1, std::memory_order_acq_rel) - 1;
        if (c == 0) delete this;
        return c;
    }

    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* pUnkOuter, REFIID riid, void** ppvObject) override {
        if (pUnkOuter) return CLASS_E_NOAGGREGATION;
        auto* drv = new (std::nothrow) reac::ReacAsioDriver();
        if (!drv) return E_OUTOFMEMORY;
        const HRESULT hr = drv->QueryInterface(riid, ppvObject);
        drv->Release();
        return hr;
    }

    HRESULT STDMETHODCALLTYPE LockServer(BOOL fLock) override {
        if (fLock) g_dll_ref_count.fetch_add(1, std::memory_order_relaxed);
        else g_dll_ref_count.fetch_sub(1, std::memory_order_relaxed);
        return S_OK;
    }

private:
    std::atomic<ULONG> ref_count_{1};
};

LONG SetRegString(HKEY root, const wchar_t* subkey, const wchar_t* value_name, const wchar_t* data) {
    HKEY hk = nullptr;
    LONG rc = RegCreateKeyExW(root, subkey, 0, nullptr, REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &hk, nullptr);
    if (rc != ERROR_SUCCESS) return rc;
    rc = RegSetValueExW(
        hk, value_name, 0, REG_SZ,
        reinterpret_cast<const BYTE*>(data),
        static_cast<DWORD>((std::wcslen(data) + 1) * sizeof(wchar_t)));
    RegCloseKey(hk);
    return rc;
}

} // namespace

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID /*lpReserved*/) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        g_reac_asio_module = hModule;
        DisableThreadLibraryCalls(hModule);
    }
    return TRUE;
}

STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, LPVOID* ppv) {
    if (!ppv) return E_POINTER;
    if (rclsid != reac::CLSID_RolandReacAsio) {
        *ppv = nullptr;
        return CLASS_E_CLASSNOTAVAILABLE;
    }
    auto* factory = new (std::nothrow) ReacClassFactory();
    if (!factory) return E_OUTOFMEMORY;
    const HRESULT hr = factory->QueryInterface(riid, ppv);
    factory->Release();
    return hr;
}

STDAPI DllCanUnloadNow() {
    return (g_dll_ref_count.load(std::memory_order_acquire) == 0) ? S_OK : S_FALSE;
}

STDAPI DllRegisterServer() {
    wchar_t module_path[MAX_PATH]{};
    if (GetModuleFileNameW(g_reac_asio_module, module_path, MAX_PATH) == 0) {
        return HRESULT_FROM_WIN32(GetLastError());
    }

    const std::wstring clsid_key = std::wstring(L"CLSID\\") + kClsidString;
    const std::wstring inproc_key = clsid_key + L"\\InprocServer32";

    LONG rc = SetRegString(HKEY_CLASSES_ROOT, clsid_key.c_str(), nullptr, kDriverDesc);
    if (rc != ERROR_SUCCESS) return HRESULT_FROM_WIN32(rc);

    rc = SetRegString(HKEY_CLASSES_ROOT, inproc_key.c_str(), nullptr, module_path);
    if (rc != ERROR_SUCCESS) return HRESULT_FROM_WIN32(rc);

    rc = SetRegString(HKEY_CLASSES_ROOT, inproc_key.c_str(), L"ThreadingModel", L"Apartment");
    if (rc != ERROR_SUCCESS) return HRESULT_FROM_WIN32(rc);

    // Standard Steinberg ASIO discovery key: HKLM\SOFTWARE\ASIO\Roland REAC ASIO
    rc = SetRegString(HKEY_LOCAL_MACHINE, kAsioRegSubkey, L"CLSID", kClsidString);
    if (rc != ERROR_SUCCESS) return HRESULT_FROM_WIN32(rc);

    rc = SetRegString(HKEY_LOCAL_MACHINE, kAsioRegSubkey, L"Description", kDriverDesc);
    if (rc != ERROR_SUCCESS) return HRESULT_FROM_WIN32(rc);

    return S_OK;
}

STDAPI DllUnregisterServer() {
    const std::wstring clsid_key = std::wstring(L"CLSID\\") + kClsidString;
    RegDeleteTreeW(HKEY_CLASSES_ROOT, clsid_key.c_str());
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, kAsioRegSubkey);
    return S_OK;
}

#endif // _WIN32
