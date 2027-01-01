#ifndef COMMON_PATH_H
#define COMMON_PATH_H

#include <stdbool.h>
#include <stddef.h>

char* absolute_path(const char* path);
size_t directory_length(const char* path);
char* find_ancestor_file(char* directory, const char* name);
void free_path(char* path);
char* join_path(const char* directory, const char* name);
bool path_exists(const char* path);
bool path_has_extension(const char* path, const char* extension);
bool path_is_absolute(const char* path);
bool path_is_current_or_parent_directory(const char* path);
bool path_is_directory(const char* path);
bool path_is_separator(char character);
const char* standard_library_path(void);
const char* strip_relative_path_prefix(const char* path);

#endif
