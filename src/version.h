// Ombro — single source of truth for version info (used by plugin.cpp and ombro.rc)
// Plain include guard (not #pragma once) so the resource compiler handles it.
#ifndef OMBRO_VERSION_H
#define OMBRO_VERSION_H

#define OMBRO_VERSION_MAJOR 0
#define OMBRO_VERSION_MINOR 1
#define OMBRO_VERSION_PATCH 0

#define OMBRO_STR2(x) #x
#define OMBRO_STR(x)  OMBRO_STR2(x)
#define OMBRO_VERSION_STRING \
    OMBRO_STR(OMBRO_VERSION_MAJOR) "." OMBRO_STR(OMBRO_VERSION_MINOR) "." OMBRO_STR(OMBRO_VERSION_PATCH)

// Shown in the host's plugin list. Plain ASCII: hosts render this narrow
// string in the ANSI code page, so UTF-8 punctuation would show as mojibake.
#define OMBRO_DESCRIPTION "Ombro v" OMBRO_VERSION_STRING " - Wireframe Math-Soundscapes"

#endif // OMBRO_VERSION_H
