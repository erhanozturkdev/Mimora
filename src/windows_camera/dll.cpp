// Entry points of the camera component, and its installation by regsvr32.
// clang-format off
#include <windows.h>
#include <shlobj.h>
// clang-format on
#include <wrl/client.h>
#include <wrl/implements.h>
#include <wrl/module.h>

#include <new>
#include <string>

#include "windows_camera/media_source.h"
#include "windows_camera/protocol.h"

using namespace mimora::windows_camera;

namespace {

HMODULE ownModule = nullptr;

class Factory final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IClassFactory> {
public:
    STDMETHODIMP CreateInstance(IUnknown* outer, REFIID id, void** result) override {
        if (!result) return E_POINTER;
        *result = nullptr;
        return outer ? CLASS_E_NOAGGREGATION : createActivate(id, result);
    }
    STDMETHODIMP LockServer(BOOL lock) override {
        auto& module = Microsoft::WRL::Module<Microsoft::WRL::InProc>::GetModule();
        if (lock) {
            module.IncrementObjectCount();
        } else {
            module.DecrementObjectCount();
        }
        return S_OK;
    }
};

// The camera service has an account of its own, which cannot read the user's folders.
std::wstring installFolder() {
    PWSTR path = nullptr;
    std::wstring result;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramFiles, 0, nullptr, &path))) {
        result = std::wstring(path) + L"\\Mimora";
    }
    CoTaskMemFree(path);
    return result;
}

HRESULT lastError() { return HRESULT_FROM_WIN32(GetLastError()); }

HRESULT setText(HKEY key, const wchar_t* name, const std::wstring& value) {
    return HRESULT_FROM_WIN32(
        RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                       static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t))));
}

}  // namespace

BOOL APIENTRY DllMain(HINSTANCE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        ownModule = module;
        DisableThreadLibraryCalls(module);
    }
    return TRUE;
}

STDAPI DllGetClassObject(REFCLSID classId, REFIID id, void** result) {
    if (!result) return E_POINTER;
    *result = nullptr;
    if (classId != kClassId) return CLASS_E_CLASSNOTAVAILABLE;
    const auto factory = Microsoft::WRL::Make<Factory>();
    return factory ? factory.CopyTo(id, result) : E_OUTOFMEMORY;
}

STDAPI DllCanUnloadNow() {
    return Microsoft::WRL::Module<Microsoft::WRL::InProc>::GetModule().GetObjectCount() == 0
               ? S_OK
               : S_FALSE;
}

// Needs administrator rights.
STDAPI DllRegisterServer() {
    std::wstring source(32768, L'\0');
    source.resize(GetModuleFileNameW(ownModule, source.data(), static_cast<DWORD>(source.size())));
    const std::wstring folder = installFolder();
    if (source.empty() || folder.empty()) return E_FAIL;
    if (!CreateDirectoryW(folder.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
        return lastError();
    }
    const std::wstring target = folder + L"\\mimora_camera.dll";
    if (lstrcmpiW(source.c_str(), target.c_str()) != 0 &&
        !CopyFileW(source.c_str(), target.c_str(), FALSE)) {
        // Windows may still be using the previous one; it can be moved away, but not replaced.
        const std::wstring old = target + L"." + std::to_wstring(GetTickCount64()) + L".old";
        if (!MoveFileExW(target.c_str(), old.c_str(), 0)) return lastError();
        MoveFileExW(old.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
        if (!CopyFileW(source.c_str(), target.c_str(), FALSE)) return lastError();
    }

    HKEY key = nullptr;
    HKEY server = nullptr;
    LSTATUS status = RegCreateKeyExW(HKEY_LOCAL_MACHINE, kClassKey, 0, nullptr, 0, KEY_WRITE,
                                     nullptr, &key, nullptr);
    if (status != ERROR_SUCCESS) return HRESULT_FROM_WIN32(status);
    status = RegCreateKeyExW(key, L"InprocServer32", 0, nullptr, 0, KEY_WRITE, nullptr, &server,
                             nullptr);
    HRESULT result = HRESULT_FROM_WIN32(status);
    if (SUCCEEDED(result)) {
        const DWORD version = kVersion;
        result = setText(key, nullptr, L"Mimora camera");
        if (SUCCEEDED(result)) result = setText(server, nullptr, target);
        if (SUCCEEDED(result)) result = setText(server, L"ThreadingModel", L"Both");
        if (SUCCEEDED(result)) {
            result = HRESULT_FROM_WIN32(RegSetValueExW(key, L"Version", 0, REG_DWORD,
                                                       reinterpret_cast<const BYTE*>(&version),
                                                       sizeof(version)));
        }
        RegCloseKey(server);
    }
    RegCloseKey(key);
    return result;
}

STDAPI DllUnregisterServer() {
    const LSTATUS status = RegDeleteTreeW(HKEY_LOCAL_MACHINE, kClassKey);
    const std::wstring file = installFolder() + L"\\mimora_camera.dll";
    if (!DeleteFileW(file.c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND) {
        MoveFileExW(file.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    }
    return status == ERROR_FILE_NOT_FOUND ? S_OK : HRESULT_FROM_WIN32(status);
}
