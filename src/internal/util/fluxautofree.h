//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#ifndef INCLUDE_FLUXUTIL_FLUXAUTOFREE_H_
#define INCLUDE_FLUXUTIL_FLUXAUTOFREE_H_
#include <internal/util/fluxtype.h>


#ifdef __cplusplus
#define FluxAutoFree(className, instance) \
impl_FluxAutoFree<className> _auto_free_##instance(&instance, false)
#define FluxAutoFreeA(className, instance) \
impl_FluxAutoFree<className> _auto_free_array_##instance(&instance, true)
template<class T>
class impl_FluxAutoFree
{
private:
    T** ptr;
    bool is_array;
public:
    impl_FluxAutoFree(T** p, bool array) {
        ptr = p;
        is_array = array;
    }

    virtual ~impl_FluxAutoFree() {
        if (ptr == NULL || *ptr == NULL) {
            return;
        }

        if (is_array) {
            delete[] *ptr;
        } else {
            delete *ptr;
        }

        *ptr = NULL;
    }
};

#endif


#endif /* INCLUDE_FLUXUTIL_FLUXAUTOFREE_H_ */
