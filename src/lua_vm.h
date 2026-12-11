/*
** $Id: lua_vm.h $
** Lua virtual machine
** See Copyright Notice in lua.h
*/

#ifndef lua_vm_h
#define lua_vm_h


#include "lua_value.h"
#include "lua_state.h"


#if !defined(LUA_NOCVTN2S)
#define cvt2str(o)	ttisnumber(o)
#else
#define cvt2str(o)	0	/* no conversion from numbers to strings */
#endif


#if !defined(LUA_NOCVTS2N)
#define cvt2num(o)	ttisstring(o)
#else
#define cvt2num(o)	0	/* no conversion from strings to numbers */
#endif


/*
** You can define LUA_FLOORN2I if you want to convert floats to integers
** by flooring them (instead of raising an error if they are not
** integral values)
*/
#if !defined(LUA_FLOORN2I)
#define LUA_FLOORN2I		F2Ieq
#endif


/*
** Rounding modes for float->integer coercion
 */
typedef enum {
  F2Ieq,     /* no rounding; accepts only integral values */
  F2Ifloor,  /* takes the floor of the number */
  F2Iceil    /* takes the ceiling of the number */
} F2Imod;


/* convert an object to a float (including string coercion) */
#define tonumber(o,n) \
	(ttisfloat(o) ? (*(n) = fltvalue(o), 1) : lua_vm_tonumber_(o,n))


/* convert an object to a float (without string coercion) */
#define tonumberns(o,n) \
	(ttisfloat(o) ? ((n) = fltvalue(o), 1) : \
	(ttisinteger(o) ? ((n) = cast_num(ivalue(o)), 1) : 0))


/* convert an object to an integer (including string coercion) */
#define tointeger(o,i) \
  (l_likely(ttisinteger(o)) ? (*(i) = ivalue(o), 1) \
                          : lua_vm_tointeger(o,i,LUA_FLOORN2I))


/* convert an object to an integer (without string coercion) */
#define tointegerns(o,i) \
  (l_likely(ttisinteger(o)) ? (*(i) = ivalue(o), 1) \
                          : lua_vm_tointegerns(o,i,LUA_FLOORN2I))


#define intop(op,v1,v2) l_castU2S(l_castS2U(v1) op l_castS2U(v2))

/*
** Shift right is the same as shift left with a negative 'y'
*/
#define lua_vm_shiftr(x,y)	lua_vm_shiftl(x,intop(-, 0, y))



LUAI_FUNC int lua_vm_equalobj (const TValue *t1, const TValue *t2);
LUAI_FUNC int lua_vm_lessthan (lua_State *L, const TValue *l, const TValue *r);
LUAI_FUNC int lua_vm_lessequal (lua_State *L, const TValue *l, const TValue *r);
LUAI_FUNC int lua_vm_tonumber_ (const TValue *obj, lua_Number *n);
LUAI_FUNC int lua_vm_tointeger (const TValue *obj, lua_Integer *p, F2Imod mode);
LUAI_FUNC int lua_vm_tointegerns (const TValue *obj, lua_Integer *p,
                                F2Imod mode);
LUAI_FUNC int lua_vm_flttointeger (lua_Number n, lua_Integer *p, F2Imod mode);
LUAI_FUNC lu_byte lua_vm_gettable (lua_State *L, const TValue *t,
                                 const TValue *key, TValue *result);
LUAI_FUNC void lua_vm_settable (lua_State *L, const TValue *t,
                              const TValue *key, TValue *value);
LUAI_FUNC void lua_vm_execute (lua_State *L, CallInfo *ci);
LUAI_FUNC void lua_vm_concat (lua_State *L, int total);
LUAI_FUNC lua_Integer lua_vm_idiv (lua_State *L, lua_Integer x, lua_Integer y);
LUAI_FUNC lua_Integer lua_vm_mod (lua_State *L, lua_Integer x, lua_Integer y);
LUAI_FUNC lua_Number lua_vm_modf (lua_State *L, lua_Number x, lua_Number y);
LUAI_FUNC lua_Integer lua_vm_shiftl (lua_Integer x, lua_Integer y);
LUAI_FUNC void lua_vm_objlen (lua_State *L, StkId ra, const TValue *rb);

#endif
