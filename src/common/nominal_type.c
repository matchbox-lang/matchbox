#include "common/nominal_type.h"
#include "common/memory.h"

static NominalType* allocate_nominal_type(Vector* types, Type representation, const char* name, size_t argument_count)
{
    size_t size = sizeof(NominalType) + argument_count * sizeof(Type);
    NominalType* nominal = allocate_zeroed_memory(1, size);
    nominal->representation = get_type_representation(representation);
    nominal->underlying = representation;
    nominal->name = name;
    nominal->argument_count = argument_count;
    nominal->arguments = (Type*)(nominal + 1);

    push_vector_item(types, nominal);

    return nominal;
}

static void resolve_nominal_reference_type(NominalType* nominal, ReferenceType reference)
{
    nominal->reference = reference;
    Type underlying = nominal->underlying;

    if (underlying.kind != TypeNominal || underlying.nominal->reference == RefNone) {
        return;
    }

    nominal->reference = underlying.nominal->reference;
}

Type add_nominal_type(Vector* types, Type representation, ReferenceType reference, const char* name,
    size_t argument_count, bool is_block, const Vector* constraints)
{
    NominalType* nominal = allocate_nominal_type(types, representation, name, argument_count);
    nominal->declaration = nominal;
    nominal->constraints = constraints;
    nominal->is_block = is_block;

    resolve_nominal_reference_type(nominal, reference);

    for (size_t i = 0; i < argument_count; i++) {
        nominal->arguments[i] = (Type){.kind = TypeGeneric, .generic_index = i};
    }

    return (Type){.kind = TypeNominal, .nominal = nominal};
}

static bool nominal_arguments_equal(const NominalType* nominal, const Vector* arguments)
{
    size_t index = 0;
    bool equal = nominal->argument_count == arguments->count;

    while (equal && index < arguments->count) {
        Type* argument = arguments->data[index];
        equal = types_equal(nominal->arguments[index], *argument);
        index++;
    }

    return equal;
}

static bool matches_nominal_type(const NominalType* nominal, const NominalType* declaration, const Vector* arguments)
{
    return nominal->declaration == declaration && nominal_arguments_equal(nominal, arguments);
}

Type get_nominal_type(Vector* types, const NominalType* declaration, Type representation, const Vector* arguments)
{
    size_t index = 0;

    while (index < types->count && !matches_nominal_type(types->data[index], declaration, arguments)) {
        index++;
    }

    if (index < types->count) {
        return (Type){.kind = TypeNominal, .nominal = types->data[index]};
    }

    NominalType* nominal = allocate_nominal_type(types, representation, declaration->name, arguments->count);
    nominal->declaration = declaration;

    resolve_nominal_reference_type(nominal, declaration->reference);

    for (size_t i = 0; i < arguments->count; i++) {
        nominal->arguments[i] = *(Type*)arguments->data[i];
    }

    return (Type){.kind = TypeNominal, .nominal = nominal};
}

