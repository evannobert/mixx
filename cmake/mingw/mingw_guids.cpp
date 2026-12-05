// MinGW-w64 missing GUID / __mingw_uuidof definitions for JUCE 8 Windows build.
#include <initguid.h>
#include <dxgi.h>

DEFINE_GUID (CLSID_SpVoice, 0x96749377, 0x3391, 0x11d2, 0x9e, 0xe3, 0x00, 0xc0, 0x4f, 0x79, 0x73, 0x96);

namespace juce { template <class ComClass> class ComSmartPtr; }

template<> const GUID& __mingw_uuidof<juce::ComSmartPtr<IDXGISurface>>() { return __uuidof (IDXGISurface); }
template<> const GUID& __mingw_uuidof<juce::ComSmartPtr<IDXGIDevice>>()  { return __uuidof (IDXGIDevice); }
