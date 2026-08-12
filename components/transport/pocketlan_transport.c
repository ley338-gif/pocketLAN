#include "pocketlan/transport.h"

#include <stdarg.h>
#include <stdio.h>

void pocketlan_transport_init(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
}

void pocketlan_transport_printf(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    vprintf(fmt, args);
    va_end(args);
}
