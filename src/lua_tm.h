/*
** $Id: lua_tm.h $
** Tag methods
** See Copyright Notice in lua.h
*/

#ifndef lua_tm_h
#define lua_tm_h


#include "lua_value.h"


/*
* WARNING: if you change the order of this enumeration,
* grep "ORDER TM" and "ORDER OP"
*/
typedef enum {
  TM_INDEX,
  TM_NEWINDEX,
  TM_GC,
  TM_MODE,
  TM_LEN,
  TM_EQ,  /* last tag method with fast access */
  TM_ADD,
  TM_SUB,
  TM_MUL,
  TM_MOD,
  TM_POW,
  TM_DIV,
  TM_IDIV,
  TM_BAND,
  TM_BOR,
  TM_BXOR,
  TM_SHL,
  TM_SHR,
  TM_UNM,
  TM_BNOT,
  TM_LT,
  TM_LE,
  TM_CONCAT,
  TM_CALL,
  TM_CLOSE,
  TM_N		/* number of elements in the enum */
} TMS;


/*
** Mask with 1 in all fast-access methods. A 1 in any of these bits
** in the flag of a (meta)table means the metatable does not have the
** corresponding metamethod field. (Bit 6 of the flag indicates that
** the table is using the dummy node.)
*/
#define maskflags	cast_byte(~(~0u << (TM_EQ + 1)))


/*
** Test whether there is no tagmethod.
** (Because tagmethods use raw accesses, the result may be an "empty" nil.)
*/
#define notm(tm)	ttisnil(tm)

#define checknoTM(mt,e)	((mt) == NULL || (mt)->flags & (1u<<(e)))

#define gfasttm(g,mt,e)  \
  (checknoTM(mt, e) ? NULL : lua_tm_gettm_(mt, e, (g)->tmname[e]))

#define fasttm(l,mt,e)	gfasttm(G(l), mt, e)

#define ttypename(x)	lua_tm_typenames_[(x) + 1]

LUAI_DDEC(const char *const lua_tm_typenames_[LUA_TOTALTYPES];)


LUAI_FUNC const char *lua_tm_objtypename (lua_State *L, const TValue *o);

LUAI_FUNC const TValue *lua_tm_gettm_ (Table *events, TMS event, TString *ename);
LUAI_FUNC const TValue *lua_tm_gettmbyobj (lua_State *L, const TValue *o,
                                                       TMS event);
LUAI_FUNC void lua_tm_init (lua_State *L);

LUAI_FUNC void lua_tm_callTM (lua_State *L, const TValue *f, const TValue *p1,
                            const TValue *p2, const TValue *p3);
LUAI_FUNC lu_byte lua_tm_callTMres (lua_State *L, const TValue *f,
                               const TValue *p1, const TValue *p2, StkId p3);
LUAI_FUNC void lua_tm_trybinTM (lua_State *L, const TValue *p1, const TValue *p2,
                              StkId res, TMS event);
LUAI_FUNC void lua_tm_tryconcatTM (lua_State *L);
LUAI_FUNC void lua_tm_trybinassocTM (lua_State *L, const TValue *p1,
       const TValue *p2, int inv, StkId res, TMS event);
LUAI_FUNC void lua_tm_trybiniTM (lua_State *L, const TValue *p1, lua_Integer i2,
                               int inv, StkId res, TMS event);
LUAI_FUNC int lua_tm_callorderTM (lua_State *L, const TValue *p1,
                                const TValue *p2, TMS event);
LUAI_FUNC int lua_tm_callorderiTM (lua_State *L, const TValue *p1, int v2,
                                 int inv, int isfloat, TMS event);

LUAI_FUNC void lua_tm_adjustvarargs (lua_State *L, struct CallInfo *ci,
                                                 const Proto *p);
LUAI_FUNC void lua_tm_getvararg (CallInfo *ci, StkId ra, TValue *rc);
LUAI_FUNC void lua_tm_getvarargs (lua_State *L, struct CallInfo *ci, StkId where,
                                              int wanted, int vatab);


#endif
