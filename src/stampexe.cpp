// Build tool (Windows): gives cid.exe, a copy of CEF's prebuilt bootstrap.exe, CID's icon
// and version information, so that Windows (taskbar, shortcuts, Task Manager) shows CID
// instead of "CEF Bootstrap Application".
//
// Usage: cid_stamp <module with the resources> <exe to update>
// The icons and version information of the exe are replaced by those of the module.

#include <windows.h>

#include <cstdio>
#include <string>
#include <vector>

namespace {

struct Resource {
    LPWSTR type;      // one of the RT_ constants
    std::wstring name; // "#<id>" or a string
    WORD language;
    std::vector<BYTE> data; // empty: to delete
};

LPCWSTR nameOf(const std::wstring &name)
{
    return name[0] == L'#' ? MAKEINTRESOURCEW(_wtoi(name.c_str() + 1)) : name.c_str();
}

std::wstring keyOf(LPCWSTR name)
{
    return IS_INTRESOURCE(name) ? L"#" + std::to_wstring(reinterpret_cast<ULONG_PTR>(name)) : std::wstring(name);
}

// All resources of these types in a module, with their data if wanted.
std::vector<Resource> collect(HMODULE module, bool withData)
{
    static const LPWSTR types[] = {RT_ICON, RT_GROUP_ICON, RT_VERSION};
    std::vector<Resource> found;
    for (LPWSTR type : types) {
        struct Context {
            std::vector<Resource> *found;
            LPWSTR type;
            bool withData;
        } context{&found, type, withData};
        EnumResourceNamesW(module, type, [](HMODULE module, LPCWSTR type, LPWSTR name, LONG_PTR param) -> BOOL {
            auto *context = reinterpret_cast<Context *>(param);
            EnumResourceLanguagesW(module, type, name, [](HMODULE module, LPCWSTR type, LPCWSTR name, WORD language,
                                                          LONG_PTR param) -> BOOL {
                auto *context = reinterpret_cast<Context *>(param);
                Resource resource{context->type, keyOf(name), language, {}};
                if (context->withData) {
                    HRSRC info = FindResourceExW(module, type, name, language);
                    const void *bytes = info ? LockResource(LoadResource(module, info)) : nullptr;
                    if (!bytes)
                        return TRUE;
                    const auto *begin = static_cast<const BYTE *>(bytes);
                    resource.data.assign(begin, begin + SizeofResource(module, info));
                }
                context->found->push_back(std::move(resource));
                return TRUE;
            }, param);
            return TRUE;
        }, reinterpret_cast<LONG_PTR>(&context));
    }
    return found;
}

} // namespace

int wmain(int argc, wchar_t **argv)
{
    if (argc != 3) {
        fwprintf(stderr, L"usage: %ls <module with the resources> <exe to update>\n", argv[0]);
        return 2;
    }
    const DWORD flags = LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE;
    HMODULE source = LoadLibraryExW(argv[1], nullptr, flags);
    HMODULE target = LoadLibraryExW(argv[2], nullptr, flags);
    if (!source || !target) {
        fwprintf(stderr, L"cid_stamp: cannot open %ls\n", source ? argv[2] : argv[1]);
        return 1;
    }
    const std::vector<Resource> added = collect(source, true);
    const std::vector<Resource> removed = collect(target, false);
    FreeLibrary(source);
    FreeLibrary(target);
    if (added.empty()) {
        fwprintf(stderr, L"cid_stamp: no icon or version information in %ls\n", argv[1]);
        return 1;
    }

    HANDLE update = BeginUpdateResourceW(argv[2], FALSE);
    if (!update) {
        fwprintf(stderr, L"cid_stamp: cannot update %ls\n", argv[2]);
        return 1;
    }
    bool ok = true;
    for (const Resource &r : removed)
        ok = UpdateResourceW(update, r.type, nameOf(r.name), r.language, nullptr, 0) && ok;
    for (const Resource &r : added)
        ok = UpdateResourceW(update, r.type, nameOf(r.name), r.language, const_cast<BYTE *>(r.data.data()),
                             DWORD(r.data.size())) && ok;
    if (!EndUpdateResourceW(update, !ok) || !ok) {
        fwprintf(stderr, L"cid_stamp: updating %ls failed\n", argv[2]);
        return 1;
    }
    return 0;
}
