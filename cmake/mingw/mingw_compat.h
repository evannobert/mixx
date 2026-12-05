#pragma once
// Declarations JUCE 8 uses that the MinGW-w64 headers lack.
// Only used in MinGW/Zig cross builds; MSVC has all of this in the Windows SDK.

#include <string.h>
#include <stdlib.h>

#ifdef __cplusplus
// UIAutomationCore.h (Windows SDK)
enum CaretPosition
{
    CaretPosition_Unknown = 0,
    CaretPosition_EndOfLine = 1,
    CaretPosition_BeginningOfLine = 2
};
#endif
