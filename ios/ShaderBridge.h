#pragma once
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
// Returns allocated UTF-8 MSL or NULL; release with VIaShaderFree.
char *VIaShaderToMSL(const uint32_t *words, size_t count);
void VIaShaderFree(char *text);
#ifdef __cplusplus
}
#endif
