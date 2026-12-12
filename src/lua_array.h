/*
** Dense arrays
** See Copyright Notice in lua.h
*/

#ifndef lua_array_h
#define lua_array_h

#include "lua_value.h"

LUAI_FUNC void lua_array_create (lua_State *L, StkId dest, int capacity);
LUAI_FUNC void lua_array_free (lua_State *L, Array *a);
LUAI_FUNC lu_byte lua_array_get (lua_State *L, Array *a, const TValue *key,
                                TValue *result);
LUAI_FUNC void lua_array_set (lua_State *L, Array *a, const TValue *key,
                             const TValue *value);
LUAI_FUNC void lua_array_append (lua_State *L, Array *a, StkId first, int count);
LUAI_FUNC void lua_array_pop (lua_State *L, Array *a, TValue *result);

#endif
