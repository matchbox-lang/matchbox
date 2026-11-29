#ifndef COMMON_IO_H
#define COMMON_IO_H

#include <stdio.h>

size_t put_file_contents(const char* filename, const void* data);
char* read_file_contents(const char* filename);
int read_stream_line(char **lineptr, size_t *n, FILE *stream);

#endif
