#define COBJMACROS
#include <windows.h>
#include <msctf.h>
#include <stdio.h>

/* Published in Mozc's src/win32/base/tsf_profile.cc. */
static const CLSID google_tip =
    {0xd5a86fd5, 0x5308, 0x47ea, {0xad, 0x16, 0x9c, 0x4e, 0xb1, 0x60, 0xec, 0x3c}};
static const GUID google_profile =
    {0x773eb24e, 0xca1d, 0x4b1b, {0xb4, 0x20, 0xfa, 0x98, 0x5b, 0xb0, 0xb8, 0x0d}};

static int diagnose(void)
{
    ITfInputProcessorProfiles *profiles;
    ITfTextInputProcessor *tip;
    IEnumTfLanguageProfiles *enumerator;
    TF_LANGUAGEPROFILE profile;
    BOOL registered = FALSE;
    BOOL enabled = FALSE;
    HRESULT tip_hr, profile_hr, enabled_hr;

    tip_hr = CoCreateInstance(&google_tip, NULL, CLSCTX_INPROC_SERVER,
                              &IID_ITfTextInputProcessor, (void **)&tip);
    printf("Google TIP COM load: 0x%08lx\n", (unsigned long)tip_hr);
    if (SUCCEEDED(tip_hr)) ITfTextInputProcessor_Release(tip);

    profile_hr = CoCreateInstance(&CLSID_TF_InputProcessorProfiles, NULL,
                                  CLSCTX_INPROC_SERVER, &IID_ITfInputProcessorProfiles,
                                  (void **)&profiles);
    if (FAILED(profile_hr))
    {
        printf("TSF initialization: 0x%08lx\n", (unsigned long)profile_hr);
        return 1;
    }

    profile_hr = ITfInputProcessorProfiles_EnumLanguageProfiles(
        profiles, 0x0411, &enumerator);
    if (profile_hr == S_OK)
    {
        while ((profile_hr = IEnumTfLanguageProfiles_Next(enumerator, 1, &profile, NULL)) == S_OK)
        {
            if (IsEqualGUID(&profile.clsid, &google_tip) &&
                IsEqualGUID(&profile.guidProfile, &google_profile))
            {
                registered = TRUE;
                break;
            }
        }
        IEnumTfLanguageProfiles_Release(enumerator);
    }
    printf("Google Japanese TSF profile: %s (0x%08lx)\n",
           registered ? "registered" : "not found", (unsigned long)profile_hr);

    enabled_hr = ITfInputProcessorProfiles_IsEnabledLanguageProfile(
        profiles, &google_tip, 0x0411, &google_profile, &enabled);
    printf("Profile enabled: %s (0x%08lx)\n", enabled ? "yes" : "no",
           (unsigned long)enabled_hr);
    ITfInputProcessorProfiles_Release(profiles);
    return tip_hr != S_OK || !registered || enabled_hr != S_OK || !enabled;
}

int wmain(void)
{
    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    int status;

    if (FAILED(hr))
    {
        printf("COM initialization: 0x%08lx\n", (unsigned long)hr);
        return 1;
    }
    status = diagnose();
    CoUninitialize();
    return status;
}
