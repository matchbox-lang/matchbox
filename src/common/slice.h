#ifndef SLICE_H
#define SLICE_H

#include "common/type.h"
#include "common/vector.h"
#include <stddef.h>

bool can_slice_type(Type source, Type destination);
Type get_slice_source(Type type);
Type get_slice_type(Vector* array_types, Type element_type, ReferenceType reference);
Type get_string_slice_type(Vector* array_types);

#endif
