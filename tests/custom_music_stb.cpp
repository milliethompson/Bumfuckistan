// stb_vorbis implementation TU for the custom-music tests. The deck viewer gets its stb_vorbis definitions from
// tools/deck_viewer/weather_sounds.cpp (C linkage); a standalone test exe needs its own copy, hence this file.
// Same compile-time config as weather_sounds.cpp so both TUs agree.
#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#include "../third_party/stb_vorbis/stb_vorbis.c"
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
