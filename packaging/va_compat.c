#define _GNU_SOURCE
#include <dlfcn.h>
#include <stddef.h>

typedef int (*MapBuffer2)(void*, unsigned int, void**, unsigned int);
typedef int (*MapBuffer)(void*, unsigned int, void**);

int vaMapBuffer2(void* display, unsigned int buffer, void** data, unsigned int flags)
{
    MapBuffer2 map2 = (MapBuffer2)dlsym(RTLD_NEXT, "vaMapBuffer2");
    if (map2) {
        return map2(display, buffer, data, flags);
    }
    MapBuffer map = (MapBuffer)dlsym(RTLD_NEXT, "vaMapBuffer");
    return map ? map(display, buffer, data) : 1;
}
