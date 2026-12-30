#ifndef NOMINAL_TYPE_H
#define NOMINAL_TYPE_H

#include "common/type.h"
#include "common/vector.h"

struct NominalType
{
    Type representation;
    Type underlying;
    ReferenceType reference;
    const char* name;
    const NominalType* declaration;
    const Vector* constraints;
    bool is_block;
    size_t argument_count;
    Type* arguments;
};

Type add_nominal_type(Vector* types, Type representation, ReferenceType reference, const char* name,
    size_t argument_count, bool is_block, const Vector* constraints);
Type get_nominal_type(Vector* types, const NominalType* declaration, Type representation, const Vector* arguments);

#endif
