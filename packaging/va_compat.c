#define _GNU_SOURCE
#include <dlfcn.h>
#include <stddef.h>

typedef int (*MapBuffer2)(void*, unsigned int, void**, unsigned int);
typedef int (*MapBuffer)(void*, unsigned int, void**);

int vaMapBuffer2(void* display, unsigned int buffer, void** data, unsigned int flags)
{
    static MapBuffer2 map2;
    static MapBuffer map;
    if (!map2 && !map) {
        map2 = (MapBuffer2)dlsym(RTLD_NEXT, "vaMapBuffer2");
        // libva can come before this library, where RTLD_NEXT does not look.
        map = (MapBuffer)dlsym(RTLD_DEFAULT, "vaMapBuffer");
    }
    if (map2) {
        return map2(display, buffer, data, flags);
    }
    return map ? map(display, buffer, data) : 1;
}
