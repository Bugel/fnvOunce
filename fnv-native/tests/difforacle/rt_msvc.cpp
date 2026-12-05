// What MSVC-target code links against inside the difforacle PE image: the compiler's memory helpers and the float
// marker. Nothing else is provided, so any other CRT call stays unresolved and the closure check excludes it.
extern "C" {
int _fltused = 0;
void* memcpy(void* d, const void* s, unsigned n) { char* a = (char*)d; const char* b = (const char*)s; while (n--) *a++ = *b++; return d; }
void* memmove(void* d, const void* s, unsigned n)
{
    char* a = (char*)d; const char* b = (const char*)s;
    if (a < b) while (n--) *a++ = *b++;
    else { a += n; b += n; while (n--) *--a = *--b; }
    return d;
}
void* memset(void* d, int c, unsigned n) { char* a = (char*)d; while (n--) *a++ = (char)c; return d; }
}
