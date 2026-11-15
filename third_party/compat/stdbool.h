/* stdbool.h for VS2005 (no C99 headers): qrcodegen.h includes it; the code is compiled as C++ (/TP) - bool is there */
#ifndef VESTA_COMPAT_STDBOOL_H
#define VESTA_COMPAT_STDBOOL_H
#ifndef __cplusplus
typedef unsigned char bool;
#define true 1
#define false 0
#endif
#endif
