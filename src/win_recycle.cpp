#include "win_recycle.h"

#include <shellapi.h>
#include <shobjidl.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

namespace app {
namespace {

bool fileExists(const std::wstring& path) {
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

} // namespace

bool recycleFile(HWND owner, const std::wstring& path) {
    ComPtr<IFileOperation> operation;
    if (FAILED(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&operation)))) {
        return false;
    }
    ComPtr<IShellItem> item;
    if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item)))) {
        return false;
    }
    // No FOF_NOCONFIRMATION: leaving it out is what lets the shell follow the
    // Recycle Bin's confirmation setting. FOFX_ADDUNDORECORD lets Ctrl+Z in
    // File Explorer bring the file back.
    if (FAILED(operation->SetOperationFlags(FOF_ALLOWUNDO | FOFX_RECYCLEONDELETE |
                                            FOFX_ADDUNDORECORD))) {
        return false;
    }
    operation->SetOwnerWindow(owner);
    if (FAILED(operation->DeleteItem(item.Get(), nullptr))) return false;
    // A cancel or a failure leaves the file in place, so its presence is the
    // answer whatever PerformOperations returns.
    operation->PerformOperations();
    return !fileExists(path);
}

} // namespace app
