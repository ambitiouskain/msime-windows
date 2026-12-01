#include <windows.h>
#include <msctf.h>
#include <cstdio>

int wmain(int argc, wchar_t **argv)
{
    if (argc != 2)
        return 1;
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(hr))
        return 2;
    HMODULE dll = LoadLibraryW(argv[1]);
    if (!dll)
        return 3;
    using GetFactory = HRESULT(STDAPICALLTYPE *)(REFCLSID, REFIID, void **);
    const auto getFactory = reinterpret_cast<GetFactory>(GetProcAddress(dll, "DllGetClassObject"));
    const CLSID ime = {0xe3062e9a, 0xd834, 0x4637, {0x89, 0x58, 0xed, 0x8c, 0xfa, 0x42, 0x7d, 0x01}};
    IClassFactory *factory = nullptr;
    if (!getFactory || FAILED(getFactory(ime, IID_IClassFactory, reinterpret_cast<void **>(&factory))))
        return 4;
    ITfThreadMgrEx *manager = nullptr;
    if (FAILED(CoCreateInstance(CLSID_TF_ThreadMgr, nullptr, CLSCTX_INPROC_SERVER, __uuidof(ITfThreadMgrEx),
                                 reinterpret_cast<void **>(&manager))))
        return 5;
    TfClientId client = TF_CLIENTID_NULL;
    // Do not activate the installed TIP or change the user's selected profile.
    if (FAILED(manager->ActivateEx(&client, TF_TMAE_NOACTIVATETIP)))
        return 6;
    int partialActivations = 0;
    for (int iteration = 0; iteration < 8; ++iteration)
    {
        ITfTextInputProcessorEx *processor = nullptr;
        hr = factory->CreateInstance(nullptr, __uuidof(ITfTextInputProcessorEx),
                                       reinterpret_cast<void **>(&processor));
        if (FAILED(hr))
            return 7;
        hr = processor->ActivateEx(manager, client, 0);
        // NOACTIVATETIP can leave the thread without an active language profile.
        // E_FAIL then follows the real Deactivate error-cleanup path, which also
        // crashed with the mixed-layout DLL. No unrelated failure is accepted.
        if (hr == E_FAIL)
        {
            ++partialActivations;
            processor->Release();
            continue;
        }
        if (FAILED(hr))
        {
            std::fprintf(stderr, "TIP activation failed: 0x%08lx\n", static_cast<unsigned long>(hr));
            processor->Release();
            return 8;
        }
        hr = processor->Deactivate();
        processor->Release();
        if (FAILED(hr))
            return 9;
    }
    manager->Deactivate();
    manager->Release();
    factory->Release();
    FreeLibrary(dll);
    CoUninitialize();
    std::printf("Real TIP lifecycle passed: 8 instances, %d partial-activation cleanups\n", partialActivations);
    return 0;
}
