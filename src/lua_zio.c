/*
** $Id: lua_zio.c $
** Buffered streams
** See Copyright Notice in lua.h
*/

#define lua_zio_c
#define LUA_CORE

#include "lua_prefix.h"


#include "lua.h"

#include "lua_limits.h"
#include "lua_zio.h"


int lua_zio_fill (ZIO *z) {
  size_t size;
  const char *buff = z->reader(z->L, z->data, &size);
  if (buff == NULL || size == 0)
    return EOZ;
  z->n = size - 1;  /* discount char being returned */
  z->p = buff;
  return cast_uchar(*(z->p++));
}


void lua_zio_init (lua_State *L, ZIO *z, lua_Reader reader, void *data) {
  z->L = L;
  z->reader = reader;
  z->data = data;
  z->n = 0;
  z->p = NULL;
}
