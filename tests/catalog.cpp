// Keep a translation unit in the reference DLL so MSBuild invokes the linker.
extern "C" __declspec(dllexport) unsigned catalog_version()
{
    return 1;
}
