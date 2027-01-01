#include "common/path.h"
#include "common/memory.h"
#include "config.h"
#include <sys/stat.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

static char* create_path(size_t length)
{
    return allocate_memory(length + 1);
}

static size_t executable_path(char* buffer, size_t capacity)
{
#ifdef _WIN32
    return GetModuleFileNameA(NULL, buffer, capacity);
#else
    ssize_t length = readlink("/proc/self/exe", buffer, capacity);

    return length > 0 ? (size_t)length : 0;
#endif
}

static bool has_trailing_separator(const char* path, size_t length)
{
    return length && path_is_separator(path[length - 1]);
}

static bool can_trim_separator(const char* path, size_t length)
{
    if (length <= 1 || (length == 3 && path[1] == ':')) {
        return false;
    }

    return has_trailing_separator(path, length);
}

static bool get_path_info(const char* path, struct stat* info)
{
    size_t length = strlen(path);

    if (!has_trailing_separator(path, length)) {
        return stat(path, info) == 0;
    }

    while (can_trim_separator(path, length)) {
        length--;
    }

    char* normalized = create_path(length);

    memcpy(normalized, path, length);

    normalized[length] = '\0';
    int status = stat(normalized, info);

    free_memory(normalized);

    return status == 0;
}

char* absolute_path(const char* path)
{
#ifdef _WIN32
    char* resolved = _fullpath(NULL, path, 0);
#else
    char* resolved = realpath(path, NULL);
#endif

    if (!resolved) {
        return NULL;
    }

    size_t length = strlen(resolved);
    char* copy = create_path(length);

    memcpy(copy, resolved, length + 1);
    free(resolved);

    return copy;
}

size_t directory_length(const char* path)
{
    size_t length = path ? strlen(path) : 0;

    while (length && !path_is_separator(path[length - 1])) {
        length--;
    }

    return length;
}

static bool move_to_parent(char* directory)
{
    size_t length = strlen(directory);

    while (can_trim_separator(directory, length)) {
        directory[--length] = '\0';
    }

    size_t parent = directory_length(directory);

    if (!parent || parent == length) {
        return false;
    }

    directory[parent] = '\0';

    return true;
}

static char* find_child_file(const char* directory, const char* name)
{
    char* candidate = join_path(directory, name);

    if (path_exists(candidate) || errno != ENOENT) {
        return candidate;
    }

    free_path(candidate);

    return NULL;
}

char* find_ancestor_file(char* directory, const char* name)
{
    char* candidate = find_child_file(directory, name);

    while (!candidate && move_to_parent(directory)) {
        candidate = find_child_file(directory, name);
    }

    return candidate;
}

void free_path(char* path)
{
    free_memory(path);
}

char* join_path(const char* directory, const char* name)
{
    size_t directory_size = strlen(directory);
    bool needs_separator = directory_size && !has_trailing_separator(directory, directory_size);
#ifdef _WIN32
    const char* separator = needs_separator ? "\\" : "";
#else
    const char* separator = needs_separator ? "/" : "";
#endif
    size_t length = directory_size + strlen(separator) + strlen(name);
    char* path = create_path(length);

    snprintf(path, length + 1, "%s%s%s", directory, separator, name);

    return path;
}

bool path_exists(const char* path)
{
    struct stat info;

    return get_path_info(path, &info);
}

bool path_has_extension(const char* path, const char* extension)
{
    size_t path_length = strlen(path);
    size_t extension_length = strlen(extension);

    if (path_length < extension_length) {
        return false;
    }

    const char* path_extension = path + path_length - extension_length;

    return strcmp(path_extension, extension) == 0;
}

bool path_is_absolute(const char* path)
{
    if (path[0] == '/') {
        return true;
    }

#ifdef _WIN32
    if (path[0] == '\\') {
        return true;
    }

    if (!path[0] || path[1] != ':') {
        return false;
    }

    return path_is_separator(path[2]);
#else
    return false;
#endif
}

bool path_is_current_or_parent_directory(const char* path)
{
    return strcmp(path, ".") == 0 || strcmp(path, "..") == 0;
}

bool path_is_directory(const char* path)
{
    struct stat info;

    return get_path_info(path, &info) && (info.st_mode & S_IFDIR);
}

bool path_is_separator(char character)
{
    return character == '/' || character == '\\';
}

const char* standard_library_path(void)
{
    static const char directory[] = PROGRAM_STD_PATH;
    static char path[32768];

    if (path_is_absolute(directory)) {
        return directory;
    }

    if (*path) {
        return path;
    }

    size_t length = executable_path(path, sizeof(path));

    if (!length || length >= sizeof(path)) {
        path[0] = '\0';

        return NULL;
    }

    path[length] = '\0';
    length = directory_length(path);

    if (!length || length + sizeof(directory) > sizeof(path)) {
        path[0] = '\0';

        return NULL;
    }

    memcpy(path + length, directory, sizeof(directory));

    return path;
}

const char* strip_relative_path_prefix(const char* path)
{
    while (path[0] == '.' && path_is_separator(path[1])) {
        path += 2;
    }

    return path;
}
