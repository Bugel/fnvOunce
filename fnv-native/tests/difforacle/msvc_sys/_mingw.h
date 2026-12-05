// difforacle shim over MinGW's _mingw.h for the clang MSVC target (no __GNUC__):
// - its fallback `#define __attribute__(x)` breaks clang's own intrinsic headers (vector types): undone;
// - its MSVC forms of the attribute macros put __declspec after declarators, which nothing accepts: GNU forms.
#include_next <_mingw.h>
#undef __attribute__
#undef __MINGW_ATTRIB_NORETURN
#define __MINGW_ATTRIB_NORETURN __attribute__((__noreturn__))
#undef __MINGW_NOTHROW
#define __MINGW_NOTHROW __attribute__((__nothrow__))
#undef __MINGW_ATTRIB_CONST
#define __MINGW_ATTRIB_CONST __attribute__((__const__))
#undef __MINGW_ATTRIB_PURE
#define __MINGW_ATTRIB_PURE __attribute__((__pure__))
#undef __MINGW_ATTRIB_MALLOC
#define __MINGW_ATTRIB_MALLOC __attribute__((__malloc__))
#undef __MINGW_ATTRIB_DEPRECATED
#define __MINGW_ATTRIB_DEPRECATED __attribute__((__deprecated__))
#undef __MINGW_ATTRIB_DEPRECATED_MSG
#define __MINGW_ATTRIB_DEPRECATED_MSG(x) __attribute__((__deprecated__(x)))
#undef __MINGW_ATTRIB_NONNULL
#define __MINGW_ATTRIB_NONNULL(arg) __attribute__((__nonnull__(arg)))
#undef __MINGW_ATTRIB_UNUSED
#define __MINGW_ATTRIB_UNUSED __attribute__((__unused__))
#undef __MINGW_ATTRIB_USED
#define __MINGW_ATTRIB_USED __attribute__((__used__))
#undef __MINGW_ATTRIB_NO_OPTIMIZE
#define __MINGW_ATTRIB_NO_OPTIMIZE
