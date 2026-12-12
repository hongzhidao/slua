/* String-keyed objects. See Copyright Notice in lua.h */
#ifndef lua_object_h
#define lua_object_h

#include "lua_value.h"

LUAI_FUNC Object *lua_object_new (lua_State *L);
LUAI_FUNC void lua_object_create (lua_State *L, StkId dest, unsigned nfields);
LUAI_FUNC void lua_object_free (lua_State *L, Object *o);
LUAI_FUNC lu_byte lua_object_get (lua_State *L, Object *o, const TValue *key,
                                 TValue *result);
LUAI_FUNC void lua_object_set (lua_State *L, Object *o, const TValue *key,
                              const TValue *value);
LUAI_FUNC int lua_object_delete (lua_State *L, Object *o, const TValue *key);
LUAI_FUNC int lua_object_next (lua_State *L, Object *o, StkId key);

#endif
