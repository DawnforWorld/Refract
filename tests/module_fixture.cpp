#define WIN32_LEAN_AND_MEAN
#include <windows.h>

// Linked normally, inspected as bytes only. Keep the local call in optimized builds.
extern "C" __declspec(dllexport) __declspec(noinline) DWORD local_helper(DWORD x)
{
    return GetCurrentProcessId() + x;
}

extern "C" __declspec(dllexport) DWORD check_result(DWORD x)
{
    return local_helper(x) ^ 37;
}

extern "C" __declspec(dllexport) const char* build_label()
{
    return "Refract module test";
}
