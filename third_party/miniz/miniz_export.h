#pragma once

// RocketSwap links miniz statically into RocketSwap.exe, so no DLL import or
// export decoration is required.
#define MINIZ_EXPORT
#define MINIZ_NO_EXPORT
