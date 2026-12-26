//
// savedefaults.h
//
// Objective-C code can't include game.h, because Pomme's types clash with Apple's.
//

#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// Fails if there's no saved data by that name, or if its size is different.
bool SaveDefaults_Read(const char* name, void* data, size_t size);
void SaveDefaults_Write(const char* name, const void* data, size_t size);
void SaveDefaults_Delete(const char* name);

#ifdef __cplusplus
}
#endif
