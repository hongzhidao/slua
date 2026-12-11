/*
** $Id: lua_mem.h $
** Interface to Memory Manager
** See Copyright Notice in lua.h
*/

#ifndef lua_mem_h
#define lua_mem_h


#include <stddef.h>

#include "lua_limits.h"
#include "lua.h"


#define lua_mem_error(L)	lua_state_throw(L, LUA_ERRMEM)


/*
** This macro tests whether it is safe to multiply 'n' by the size of
** type 't' without overflows. Because 'e' is always constant, it avoids
** the runtime division MAX_SIZET/(e).
** (The macro is somewhat complex to avoid warnings:  The 'sizeof'
** comparison avoids a runtime comparison when overflow cannot occur.
** The compiler should be able to optimize the real test by itself, but
** when it does it, it may give a warning about "comparison is always
** false due to limited range of data type"; the +1 tricks the compiler,
** avoiding this warning but also this optimization.)
*/
#define lua_mem_testsize(n,e)  \
	(sizeof(n) >= sizeof(size_t) && cast_sizet((n)) + 1 > MAX_SIZET/(e))

#define lua_mem_checksize(L,n,e)  \
	(lua_mem_testsize(n,e) ? lua_mem_toobig(L) : cast_void(0))


/*
** Computes the minimum between 'n' and 'MAX_SIZET/sizeof(t)', so that
** the result is not larger than 'n' and cannot overflow a 'size_t'
** when multiplied by the size of type 't'. (Assumes that 'n' is an
** 'int' and that 'int' is not larger than 'size_t'.)
*/
#define lua_mem_limitN(n,t)  \
  ((cast_sizet(n) <= MAX_SIZET/sizeof(t)) ? (n) :  \
     cast_int((MAX_SIZET/sizeof(t))))


/*
** Arrays of chars do not need any test
*/
#define lua_mem_reallocvchar(L,b,on,n)  \
  cast_charp(lua_mem_saferealloc_(L, (b), (on)*sizeof(char), (n)*sizeof(char)))

#define lua_mem_freemem(L, b, s)	lua_mem_free_(L, (b), (s))
#define lua_mem_free(L, b)		lua_mem_free_(L, (b), sizeof(*(b)))
#define lua_mem_freearray(L, b, n)   lua_mem_free_(L, (b), (n)*sizeof(*(b)))

#define lua_mem_new(L,t)		cast(t*, lua_mem_malloc_(L, sizeof(t), 0))
#define lua_mem_newvector(L,n,t)  \
	cast(t*, lua_mem_malloc_(L, cast_sizet(n)*sizeof(t), 0))
#define lua_mem_newvectorchecked(L,n,t) \
  (lua_mem_checksize(L,n,sizeof(t)), lua_mem_newvector(L,n,t))

#define lua_mem_newobject(L,tag,s)	lua_mem_malloc_(L, (s), tag)

#define lua_mem_newblock(L, size)	lua_mem_newvector(L, size, char)

#define lua_mem_growvector(L,v,nelems,size,t,limit,e) \
	((v)=cast(t *, lua_mem_growaux_(L,v,nelems,&(size),sizeof(t), \
                         lua_mem_limitN(limit,t),e)))

#define lua_mem_reallocvector(L, v,oldn,n,t) \
   (cast(t *, lua_mem_realloc_(L, v, cast_sizet(oldn) * sizeof(t), \
                                  cast_sizet(n) * sizeof(t))))

#define lua_mem_shrinkvector(L,v,size,fs,t) \
   ((v)=cast(t *, lua_mem_shrinkvector_(L, v, &(size), fs, sizeof(t))))

LUAI_FUNC l_noret lua_mem_toobig (lua_State *L);

/* not to be called directly */
LUAI_FUNC void *lua_mem_realloc_ (lua_State *L, void *block, size_t oldsize,
                                                          size_t size);
LUAI_FUNC void *lua_mem_saferealloc_ (lua_State *L, void *block, size_t oldsize,
                                                              size_t size);
LUAI_FUNC void lua_mem_free_ (lua_State *L, void *block, size_t osize);
LUAI_FUNC void *lua_mem_growaux_ (lua_State *L, void *block, int nelems,
                               int *size, unsigned size_elem, int limit,
                               const char *what);
LUAI_FUNC void *lua_mem_shrinkvector_ (lua_State *L, void *block, int *nelem,
                                    int final_n, unsigned size_elem);
LUAI_FUNC void *lua_mem_malloc_ (lua_State *L, size_t size, int tag);

#endif

