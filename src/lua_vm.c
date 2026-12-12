/*
** $Id: lua_vm.c $
** Lua virtual machine
** See Copyright Notice in lua.h
*/

#define lua_vm_c
#define LUA_CORE

#include "lua_prefix.h"

#include <math.h>
#include <stdio.h>

#include "lua.h"

#include "lua_array.h"
#include "lua_debug.h"
#include "lua_func.h"
#include "lua_gc.h"
#include "lua_opcodes.h"
#include "lua_state.h"
#include "lua_table.h"
#include "lua_value.h"
#include "lua_vm.h"


/*
** By default, use jump tables in the main interpreter loop on gcc
** and compatible compilers.
*/
#if !defined(LUA_USE_JUMPTABLE)
#if defined(__GNUC__)
#define LUA_USE_JUMPTABLE	1
#else
#define LUA_USE_JUMPTABLE	0
#endif
#endif



/*
** The index can become fractional, so keep the original limit even if
** the loop starts with an integer index and step.
*/
static int inforrange (StkId ra, int descending) {
  const TValue *limit = s2v(ra);
  const TValue *idx = s2v(ra + 2);
  return descending ? lua_value_lenum(limit, idx) : lua_value_lenum(idx, limit);
}


/* Reorder [initial value, limit, step] to [limit, step, index]. */
static int forprep (lua_State *L, StkId ra) {
  TValue *pinit = s2v(ra);
  TValue *plimit = s2v(ra + 1);
  TValue *pstep = s2v(ra + 2);
  int descending;
  if (ttisinteger(pinit) && ttisinteger(pstep)) {
    lua_Integer init = ivalue(pinit);
    lua_Integer step = ivalue(pstep);
    if (step == 0)
      lua_debug_runerror(L, "'for' step is zero");
    if (ttisnumber(plimit)) {
      setobj(L, pinit, plimit);
    }
    else if (!lua_value_strton(plimit, pinit))
      lua_debug_forerror(L, plimit, "limit");
    setivalue(plimit, step);
    chgivalue(pstep, init);
    descending = step < 0;
  }
  else {  /* a non-integer initial value or step selects float arithmetic */
    lua_Number init, limit, step;
    if (l_unlikely(!tonumber(plimit, &limit)))
      lua_debug_forerror(L, plimit, "limit");
    if (l_unlikely(!tonumber(pstep, &step)))
      lua_debug_forerror(L, pstep, "step");
    if (l_unlikely(!tonumber(pinit, &init)))
      lua_debug_forerror(L, pinit, "initial value");
    if (step == 0)
      lua_debug_runerror(L, "'for' step is zero");
    setfltvalue(pinit, limit);
    setfltvalue(plimit, step);
    setfltvalue(pstep, init);
    descending = luai_numlt(step, 0);
  }
  return !inforrange(ra, descending);  /* skip the loop? */
}


/* Advance from the value left by the body, without wrapping an integer. */
static int forloop (lua_State *L, StkId ra) {
  const TValue *pstep = s2v(ra + 1);
  TValue *idx = s2v(ra + 2);
  int descending;
  if (ttisinteger(idx) && ttisinteger(pstep)) {
    lua_Integer old = ivalue(idx);
    lua_Integer step = ivalue(pstep);
    lua_Integer next = intop(+, old, step);
    descending = step < 0;
    if (descending ? next > old : next < old)
      return 0;  /* overflow */
    chgivalue(idx, next);
  }
  else {
    lua_Number step = nvalue(pstep);
    lua_Number next = luai_numadd(L, nvalue(idx), step);
    setfltvalue(idx, next);
    descending = luai_numlt(step, 0);
  }
  return inforrange(ra, descending);
}


/*
** create a new Lua closure, push it in the stack, and initialize
** its upvalues.
*/
static void pushclosure (lua_State *L, Proto *p, UpVal **encup, StkId base,
                         StkId ra) {
  int nup = p->sizeupvalues;
  Upvaldesc *uv = p->upvalues;
  int i;
  LClosure *ncl = lua_func_newLclosure(L, nup);
  ncl->p = p;
  setclLvalue2s(L, ra, ncl);  /* anchor new closure in stack */
  for (i = 0; i < nup; i++) {  /* fill in its upvalues */
    if (uv[i].instack)  /* upvalue refers to local variable? */
      ncl->upvals[i] = lua_func_findupval(L, base + uv[i].idx);
    else  /* get upvalue from enclosing function */
      ncl->upvals[i] = encup[uv[i].idx];
    lua_gc_objbarrier(L, ncl, ncl->upvals[i]);
  }
}


/*
** {==================================================================
** Macros for arithmetic/bitwise/comparison opcodes in 'lua_vm_execute'
**
** All these macros are to be used exclusively inside the main
** interpreter loop (function lua_vm_execute) and may access directly
** the local variables of that function (L, i, pc, ci, etc.).
** ===================================================================
*/

#define l_addi(L,a,b)	intop(+, a, b)
#define l_subi(L,a,b)	intop(-, a, b)
#define l_muli(L,a,b)	intop(*, a, b)
#define l_band(a,b)	intop(&, a, b)
#define l_bor(a,b)	intop(|, a, b)
#define l_bxor(a,b)	intop(^, a, b)

#define l_lti(a,b)	(a < b)
#define l_lei(a,b)	(a <= b)
#define l_gti(a,b)	(a > b)
#define l_gei(a,b)	(a >= b)


/*
** Arithmetic operations with immediate operands. 'iop' is the integer
** operation, 'fop' is the float operation.
*/
#define op_arithI(L,iop,fop) {  \
  TValue *ra = vRA(i); \
  TValue *v1 = vRB(i);  \
  int imm = GETARG_sC(i);  \
  if (ttisinteger(v1)) {  \
    lua_Integer iv1 = ivalue(v1);  \
    setivalue(ra, iop(L, iv1, imm));  \
  }  \
  else if (ttisfloat(v1)) {  \
    lua_Number nb = fltvalue(v1);  \
    lua_Number fimm = cast_num(imm);  \
    setfltvalue(ra, fop(L, nb, fimm)); \
  }  \
  else halfProtect(lua_debug_typeerror(L, v1, "perform arithmetic on")); }


/*
** Auxiliary function for arithmetic operations over floats and others
** with two operands.
*/
#define op_arithf_aux(L,v1,v2,fop) {  \
  lua_Number n1; lua_Number n2;  \
  if (tonumberns(v1, n1) && tonumberns(v2, n2)) {  \
    StkId ra = RA(i);  \
    setfltvalue(s2v(ra), fop(L, n1, n2));  \
  }  \
  else halfProtect(lua_debug_opinterror(L, v1, v2, "perform arithmetic on")); }


/*
** Arithmetic operations over floats and others with register operands.
*/
#define op_arithf(L,fop) {  \
  TValue *v1 = vRB(i);  \
  TValue *v2 = vRC(i);  \
  op_arithf_aux(L, v1, v2, fop); }


/*
** Arithmetic operations with K operands for floats.
*/
#define op_arithfK(L,fop) {  \
  TValue *v1 = vRB(i);  \
  TValue *v2 = KC(i); lua_assert(ttisnumber(v2));  \
  op_arithf_aux(L, v1, v2, fop); }


/*
** Arithmetic operations over integers and floats.
*/
#define op_arith_aux(L,v1,v2,iop,fop) {  \
  if (ttisinteger(v1) && ttisinteger(v2)) {  \
    StkId ra = RA(i); \
    lua_Integer i1 = ivalue(v1); lua_Integer i2 = ivalue(v2);  \
    setivalue(s2v(ra), iop(L, i1, i2));  \
  }  \
  else op_arithf_aux(L, v1, v2, fop); }


/*
** Arithmetic operations with register operands.
*/
#define op_arith(L,iop,fop) {  \
  TValue *v1 = vRB(i);  \
  TValue *v2 = vRC(i);  \
  op_arith_aux(L, v1, v2, iop, fop); }


/*
** Arithmetic operations with K operands.
*/
#define op_arithK(L,iop,fop) {  \
  TValue *v1 = vRB(i);  \
  TValue *v2 = KC(i); lua_assert(ttisnumber(v2));  \
  op_arith_aux(L, v1, v2, iop, fop); }


/*
** Bitwise operations with constant operand.
*/
#define op_bitwiseK(L,op) {  \
  TValue *v1 = vRB(i);  \
  TValue *v2 = KC(i);  \
  lua_Integer i1;  \
  lua_Integer i2 = ivalue(v2);  \
  if (tointegerns(v1, &i1)) {  \
    StkId ra = RA(i); \
    setivalue(s2v(ra), op(i1, i2));  \
  }  \
  else halfProtect(lua_debug_bitwiseerror(L, v1, v2)); }


/*
** Bitwise operations with register operands.
*/
#define op_bitwise(L,op) {  \
  TValue *v1 = vRB(i);  \
  TValue *v2 = vRC(i);  \
  lua_Integer i1; lua_Integer i2;  \
  if (tointegerns(v1, &i1) && tointegerns(v2, &i2)) {  \
    StkId ra = RA(i); \
    setivalue(s2v(ra), op(i1, i2));  \
  }  \
  else halfProtect(lua_debug_bitwiseerror(L, v1, v2)); }


/*
** Order operations with register operands. 'opn' actually works
** for all numbers, but the fast track improves performance for
** integers.
*/
#define op_order(L,opi,opn,other) {  \
  TValue *ra = vRA(i); \
  int cond;  \
  TValue *rb = vRB(i);  \
  if (ttisinteger(ra) && ttisinteger(rb)) {  \
    lua_Integer ia = ivalue(ra);  \
    lua_Integer ib = ivalue(rb);  \
    cond = opi(ia, ib);  \
  }  \
  else if (ttisnumber(ra) && ttisnumber(rb))  \
    cond = opn(ra, rb);  \
  else  \
    Protect(cond = other(L, ra, rb));  \
  docondjump(); }


/*
** Order operations with immediate operand. (Immediate operand is
** always small enough to have an exact representation as a float.)
*/
#define op_orderI(L,opi,opf,inv) {  \
  TValue *ra = vRA(i); \
  int cond;  \
  int im = GETARG_sB(i);  \
  if (ttisinteger(ra))  \
    cond = opi(ivalue(ra), im);  \
  else if (ttisfloat(ra)) {  \
    lua_Number fa = fltvalue(ra);  \
    lua_Number fim = cast_num(im);  \
    cond = opf(fa, fim);  \
  }  \
  else {  \
    TValue n;  \
    setivalue(&n, im);  \
    halfProtect(lua_debug_ordererror(L, (inv) ? &n : ra, (inv) ? ra : &n));  \
  }  \
  docondjump(); }

/* }================================================================== */


/*
** {==================================================================
** Function 'lua_vm_execute': main interpreter loop
** ===================================================================
*/

/*
** some macros for common tasks in 'lua_vm_execute'
*/


#define RA(i)	(base+GETARG_A(i))
#define vRA(i)	s2v(RA(i))
#define RB(i)	(base+GETARG_B(i))
#define vRB(i)	s2v(RB(i))
#define KB(i)	(k+GETARG_B(i))
#define RC(i)	(base+GETARG_C(i))
#define vRC(i)	s2v(RC(i))
#define KC(i)	(k+GETARG_C(i))
#define RKC(i)	((TESTARG_k(i)) ? k + GETARG_C(i) : s2v(base + GETARG_C(i)))

/* A large global name index is encoded in the following EXTRAARG. */
l_sinline int globalindex (Instruction i, const Instruction **pc) {
  int index = GETARG_Bx(i);
  if (l_unlikely(index == MAXARG_Bx)) {
    index = GETARG_Ax(**pc);
    (*pc)++;
  }
  return index;
}


#define updatebase(ci)	(base = ci->func.p + 1)

#define dojump(i,e)	(pc += GETARG_sJ(i) + (e))


/* for test instructions, execute the jump instruction that follows it */
#define donextjump()	{ Instruction ni = *pc; dojump(ni, 1); }

/*
** do a conditional jump: skip next instruction if 'cond' is not what
** was expected (parameter 'k'), else do next instruction, which must
** be a jump.
*/
#define docondjump()	if (cond != GETARG_k(i)) pc++; else donextjump();


/*
** Correct global 'pc'.
*/
#define savepc(ci)	(ci->u.l.savedpc = pc)


/*
** Whenever code can raise errors, the global 'pc' and the global
** 'top' must be correct to report occasional errors.
*/
#define savestate(L,ci)		(savepc(ci), L->top.p = ci->top.p)


/*
** Protect code that can raise errors or move the stack.
*/
#define Protect(exp)  (savestate(L,ci), (exp), updatebase(ci))

/* special version that does not change the top */
#define ProtectNT(exp)  (savepc(ci), (exp), updatebase(ci))

/*
** Protect code that can only raise errors. (That is, it cannot change
** the stack.)
*/
#define halfProtect(exp)  (savestate(L,ci), (exp))

/* 'c' is the limit of live values in the stack. */
#define checkGC(L,c)  \
  lua_gc_condGC(L, (savepc(ci), L->top.p = (c)), updatebase(ci))


/* Keep all live slots visible to the collector while raising the error,
** including open results consumed by the next instruction. */
static l_noret interruptvm (lua_State *L, CallInfo *ci, const Instruction *pc) {
  ci->u.l.savedpc = pc;
  if (!lua_opcodes_isIT(*(pc - 1)) || L->top.p < ci->top.p)
    L->top.p = ci->top.p;
  lua_state_interrupt(L);
}


#define vmfetch() { \
  i = *(pc++); \
  if (l_unlikely(interruptpending(L))) interruptvm(L, ci, pc); \
}

#define vmdispatch(o)	switch(o)
#define vmcase(l)	case l:
#define vmbreak		break


void lua_vm_execute (lua_State *L, CallInfo *ci) {
  LClosure *cl;
  TValue *k;
  StkId base;
  const Instruction *pc;
#if LUA_USE_JUMPTABLE
#include "lua_jumptab.h"
#endif
 startfunc:
  cl = ci_func(ci);
  k = cl->p->k;
  pc = ci->u.l.savedpc;
  base = ci->func.p + 1;
  /* main loop of interpreter */
  for (;;) {
    Instruction i;  /* instruction being executed */
    vmfetch();
    #if 0
    { /* low-level line tracing for debugging Lua */
      #include "lua_opnames.h"
      int pcrel = pcRel(pc, cl->p);
      printf("line: %d; %s (%d)\n", lua_debug_getfuncline(cl->p, pcrel),
             opnames[GET_OPCODE(i)], pcrel);
    }
    #endif
    lua_assert(base == ci->func.p + 1);
    lua_assert(base <= L->top.p && L->top.p <= L->stack_last.p);
    /* for tests, invalidate top for instructions not expecting it */
    lua_assert(lua_opcodes_isIT(i) || (cast_void(L->top.p = base), 1));
    vmdispatch (GET_OPCODE(i)) {
      vmcase(OP_MOVE) {
        StkId ra = RA(i);
        setobjs2s(L, ra, RB(i));
        vmbreak;
      }
      vmcase(OP_LOADI) {
        StkId ra = RA(i);
        lua_Integer b = GETARG_sBx(i);
        setivalue(s2v(ra), b);
        vmbreak;
      }
      vmcase(OP_LOADF) {
        StkId ra = RA(i);
        int b = GETARG_sBx(i);
        setfltvalue(s2v(ra), cast_num(b));
        vmbreak;
      }
      vmcase(OP_LOADK) {
        StkId ra = RA(i);
        TValue *rb = k + GETARG_Bx(i);
        setobj2s(L, ra, rb);
        vmbreak;
      }
      vmcase(OP_LOADKX) {
        StkId ra = RA(i);
        TValue *rb;
        rb = k + GETARG_Ax(*pc); pc++;
        setobj2s(L, ra, rb);
        vmbreak;
      }
      vmcase(OP_LOADFALSE) {
        StkId ra = RA(i);
        setbfvalue(s2v(ra));
        vmbreak;
      }
      vmcase(OP_LFALSESKIP) {
        StkId ra = RA(i);
        setbfvalue(s2v(ra));
        pc++;  /* skip next instruction */
        vmbreak;
      }
      vmcase(OP_LOADTRUE) {
        StkId ra = RA(i);
        setbtvalue(s2v(ra));
        vmbreak;
      }
      vmcase(OP_LOADNIL) {
        StkId ra = RA(i);
        int b = GETARG_B(i);
        do {
          setnilvalue(s2v(ra++));
        } while (b--);
        vmbreak;
      }
      vmcase(OP_GETUPVAL) {
        StkId ra = RA(i);
        int b = GETARG_B(i);
        setobj2s(L, ra, cl->upvals[b]->v.p);
        vmbreak;
      }
      vmcase(OP_SETUPVAL) {
        StkId ra = RA(i);
        UpVal *uv = cl->upvals[GETARG_B(i)];
        setobj(L, uv->v.p, s2v(ra));
        lua_gc_barrier(L, uv, s2v(ra));
        vmbreak;
      }
      vmcase(OP_GETTABUP) {
        Protect(lua_value_getindex(L, cl->upvals[GETARG_B(i)]->v.p, KC(i), vRA(i)));
        vmbreak;
      }
      vmcase(OP_GETTABLE) {
        Protect(lua_value_getindex(L, vRB(i), vRC(i), vRA(i)));
        vmbreak;
      }
      vmcase(OP_GETI) {
        TValue key;
        setivalue(&key, GETARG_C(i));
        Protect(lua_value_getindex(L, vRB(i), &key, vRA(i)));
        vmbreak;
      }
      vmcase(OP_GETFIELD) {
        Protect(lua_value_getindex(L, vRB(i), KC(i), vRA(i)));
        vmbreak;
      }
      vmcase(OP_SETTABUP) {
        Protect(lua_value_setindex(L, cl->upvals[GETARG_A(i)]->v.p, KB(i), RKC(i)));
        vmbreak;
      }
      vmcase(OP_SETTABLE) {
        Protect(lua_value_setindex(L, vRA(i), vRB(i), RKC(i)));
        vmbreak;
      }
      vmcase(OP_SETI) {
        TValue key;
        setivalue(&key, GETARG_B(i));
        Protect(lua_value_setindex(L, vRA(i), &key, RKC(i)));
        vmbreak;
      }
      vmcase(OP_SETFIELD) {
        Protect(lua_value_setindex(L, vRA(i), KB(i), RKC(i)));
        vmbreak;
      }
      vmcase(OP_NEWTABLE) {
        StkId ra = RA(i);
        unsigned b = cast_uint(GETARG_vB(i));  /* log2(hash size) + 1 */
        unsigned c = cast_uint(GETARG_vC(i));  /* array size */
        Table *t;
        if (b > 0)
          b = 1u << (b - 1);  /* hash size is 2^(b - 1) */
        if (TESTARG_k(i)) {  /* non-zero extra argument? */
          lua_assert(GETARG_Ax(*pc) != 0);
          /* add it to array size */
          c += cast_uint(GETARG_Ax(*pc)) * (MAXARG_vC + 1);
        }
        pc++;  /* skip extra argument */
        L->top.p = ra + 1;  /* correct top in case of emergency GC */
        t = lua_table_new(L);  /* memory allocation */
        sethvalue2s(L, ra, t);
        if (b != 0 || c != 0)
          lua_table_resize(L, t, c, b);  /* idem */
        checkGC(L, ra + 1);
        vmbreak;
      }
      vmcase(OP_SELF) {
        StkId ra = RA(i);
        TValue *rb = vRB(i);
        setobj2s(L, ra + 1, rb);
        Protect(lua_value_getindex(L, rb, KC(i), s2v(ra)));
        vmbreak;
      }
      vmcase(OP_NEWARRAY) {
        StkId ra = RA(i);
        int n = GETARG_B(i) - 1;
        StkId dest;
        if (n < 0) n = cast_int(L->top.p - ra);
        L->top.p = ra + n;
        savepc(ci);
        /* Anchor the new array above its source values until they are copied. */
        lua_state_checkstack(L, 1);
        updatebase(ci);
        ra = RA(i);
        dest = L->top.p++;
        setnilvalue2s(dest);
        lua_array_create(L, dest, n);
        lua_array_append(L, arrvalue(s2v(dest)), ra, n);
        setobjs2s(L, ra, dest);
        checkGC(L, ra + 1);
        vmbreak;
      }
      vmcase(OP_ARRAYAPPEND) {
        StkId ra = RA(i);
        int n = GETARG_B(i) - 1;
        if (n < 0) n = cast_int(L->top.p - (ra + 1));
        L->top.p = ra + 1 + n;
        savepc(ci);
        lua_array_append(L, arrvalue(s2v(ra)), ra + 1, n);
        checkGC(L, ra + 1);
        vmbreak;
      }
      vmcase(OP_ADDI) {
        op_arithI(L, l_addi, luai_numadd);
        vmbreak;
      }
      vmcase(OP_ADDK) {
        op_arithK(L, l_addi, luai_numadd);
        vmbreak;
      }
      vmcase(OP_SUBK) {
        op_arithK(L, l_subi, luai_numsub);
        vmbreak;
      }
      vmcase(OP_MULK) {
        op_arithK(L, l_muli, luai_nummul);
        vmbreak;
      }
      vmcase(OP_MODK) {
        savestate(L, ci);  /* in case of division by 0 */
        op_arithK(L, lua_value_mod, lua_value_modf);
        vmbreak;
      }
      vmcase(OP_POWK) {
        op_arithfK(L, luai_numpow);
        vmbreak;
      }
      vmcase(OP_DIVK) {
        op_arithfK(L, luai_numdiv);
        vmbreak;
      }
      vmcase(OP_IDIVK) {
        savestate(L, ci);  /* in case of division by 0 */
        op_arithK(L, lua_value_idiv, luai_numidiv);
        vmbreak;
      }
      vmcase(OP_BANDK) {
        op_bitwiseK(L, l_band);
        vmbreak;
      }
      vmcase(OP_BORK) {
        op_bitwiseK(L, l_bor);
        vmbreak;
      }
      vmcase(OP_BXORK) {
        op_bitwiseK(L, l_bxor);
        vmbreak;
      }
      vmcase(OP_SHLI) {
        StkId ra = RA(i);
        TValue *rb = vRB(i);
        int ic = GETARG_sC(i);
        lua_Integer ib;
        if (tointegerns(rb, &ib)) {
          setivalue(s2v(ra), lua_value_shiftl(ic, ib));
        }
        else halfProtect(lua_debug_bitwiseerror(L, rb, rb));
        vmbreak;
      }
      vmcase(OP_SHRI) {
        StkId ra = RA(i);
        TValue *rb = vRB(i);
        int ic = GETARG_sC(i);
        lua_Integer ib;
        if (tointegerns(rb, &ib)) {
          setivalue(s2v(ra), lua_value_shiftl(ib, -ic));
        }
        else halfProtect(lua_debug_bitwiseerror(L, rb, rb));
        vmbreak;
      }
      vmcase(OP_ADD) {
        op_arith(L, l_addi, luai_numadd);
        vmbreak;
      }
      vmcase(OP_SUB) {
        op_arith(L, l_subi, luai_numsub);
        vmbreak;
      }
      vmcase(OP_MUL) {
        op_arith(L, l_muli, luai_nummul);
        vmbreak;
      }
      vmcase(OP_MOD) {
        savestate(L, ci);  /* in case of division by 0 */
        op_arith(L, lua_value_mod, lua_value_modf);
        vmbreak;
      }
      vmcase(OP_POW) {
        op_arithf(L, luai_numpow);
        vmbreak;
      }
      vmcase(OP_DIV) {  /* float division (always with floats) */
        op_arithf(L, luai_numdiv);
        vmbreak;
      }
      vmcase(OP_IDIV) {  /* floor division */
        savestate(L, ci);  /* in case of division by 0 */
        op_arith(L, lua_value_idiv, luai_numidiv);
        vmbreak;
      }
      vmcase(OP_BAND) {
        op_bitwise(L, l_band);
        vmbreak;
      }
      vmcase(OP_BOR) {
        op_bitwise(L, l_bor);
        vmbreak;
      }
      vmcase(OP_BXOR) {
        op_bitwise(L, l_bxor);
        vmbreak;
      }
      vmcase(OP_SHL) {
        op_bitwise(L, lua_value_shiftl);
        vmbreak;
      }
      vmcase(OP_SHR) {
        op_bitwise(L, lua_value_shiftr);
        vmbreak;
      }
      vmcase(OP_UNM) {
        StkId ra = RA(i);
        TValue *rb = vRB(i);
        lua_Number nb;
        if (ttisinteger(rb)) {
          lua_Integer ib = ivalue(rb);
          setivalue(s2v(ra), intop(-, 0, ib));
        }
        else if (tonumberns(rb, nb)) {
          setfltvalue(s2v(ra), luai_numunm(L, nb));
        }
        else
          halfProtect(lua_debug_typeerror(L, rb, "perform arithmetic on"));
        vmbreak;
      }
      vmcase(OP_BNOT) {
        StkId ra = RA(i);
        TValue *rb = vRB(i);
        lua_Integer ib;
        if (tointegerns(rb, &ib)) {
          setivalue(s2v(ra), intop(^, ~l_castS2U(0), ib));
        }
        else
          halfProtect(lua_debug_bitwiseerror(L, rb, rb));
        vmbreak;
      }
      vmcase(OP_NOT) {
        StkId ra = RA(i);
        TValue *rb = vRB(i);
        if (l_isfalse(rb))
          setbtvalue(s2v(ra));
        else
          setbfvalue(s2v(ra));
        vmbreak;
      }
      vmcase(OP_LEN) {
        StkId ra = RA(i);
        Protect(lua_value_objlen(L, ra, vRB(i)));
        vmbreak;
      }
      vmcase(OP_CONCAT) {
        StkId ra = RA(i);
        int n = GETARG_B(i);  /* number of elements to concatenate */
        L->top.p = ra + n;  /* mark the end of concat operands */
        ProtectNT(lua_value_concat(L, n));
        checkGC(L, L->top.p); /* 'lua_value_concat' ensures correct top */
        vmbreak;
      }
      vmcase(OP_CLOSE) {
        StkId ra = RA(i);
        L->top.p = ci->top.p;
        lua_func_closeupval(L, ra);
        vmbreak;
      }
      vmcase(OP_JMP) {
        dojump(i, 0);
        vmbreak;
      }
      vmcase(OP_EQ) {
        StkId ra = RA(i);
        TValue *rb = vRB(i);
        int cond = lua_value_equalobj(s2v(ra), rb);
        docondjump();
        vmbreak;
      }
      vmcase(OP_LT) {
        op_order(L, l_lti, lua_value_ltnum, lua_value_lessthan);
        vmbreak;
      }
      vmcase(OP_LE) {
        op_order(L, l_lei, lua_value_lenum, lua_value_lessequal);
        vmbreak;
      }
      vmcase(OP_EQK) {
        StkId ra = RA(i);
        TValue *rb = KB(i);
        int cond = lua_value_equalobj(s2v(ra), rb);
        docondjump();
        vmbreak;
      }
      vmcase(OP_EQI) {
        StkId ra = RA(i);
        int cond;
        int im = GETARG_sB(i);
        if (ttisinteger(s2v(ra)))
          cond = (ivalue(s2v(ra)) == im);
        else if (ttisfloat(s2v(ra)))
          cond = luai_numeq(fltvalue(s2v(ra)), cast_num(im));
        else
          cond = 0;  /* other types cannot be equal to a number */
        docondjump();
        vmbreak;
      }
      vmcase(OP_LTI) {
        op_orderI(L, l_lti, luai_numlt, 0);
        vmbreak;
      }
      vmcase(OP_LEI) {
        op_orderI(L, l_lei, luai_numle, 0);
        vmbreak;
      }
      vmcase(OP_GTI) {
        op_orderI(L, l_gti, luai_numgt, 1);
        vmbreak;
      }
      vmcase(OP_GEI) {
        op_orderI(L, l_gei, luai_numge, 1);
        vmbreak;
      }
      vmcase(OP_TEST) {
        StkId ra = RA(i);
        int cond = !l_isfalse(s2v(ra));
        docondjump();
        vmbreak;
      }
      vmcase(OP_TESTSET) {
        StkId ra = RA(i);
        TValue *rb = vRB(i);
        if (l_isfalse(rb) == GETARG_k(i))
          pc++;
        else {
          setobj2s(L, ra, rb);
          donextjump();
        }
        vmbreak;
      }
      vmcase(OP_CALL) {
        StkId ra = RA(i);
        CallInfo *newci;
        int b = GETARG_B(i);
        int nresults = GETARG_C(i) - 1;
        if (b != 0)  /* fixed number of arguments? */
          L->top.p = ra + b;  /* top signals number of arguments */
        /* else previous instruction set top */
        savepc(ci);  /* in case of errors */
        if ((newci = lua_func_precall(L, ra, nresults)) == NULL)
          updatebase(ci);  /* C call may have moved the stack */
        else {  /* Lua call: run function in this same C frame */
          ci = newci;
          goto startfunc;
        }
        vmbreak;
      }
      vmcase(OP_TAILCALL) {
        StkId ra = RA(i);
        int b = GETARG_B(i);  /* number of arguments + 1 (function) */
        int n;  /* number of results when calling a C function */
        if (b != 0)
          L->top.p = ra + b;
        /* else previous instruction set top */
        savepc(ci);  /* several calls here can raise errors */
        if (TESTARG_k(i))
          lua_func_closeupval(L, base);  /* close upvalues from current call */
        if ((n = lua_func_pretailcall(L, ci, ra)) < 0)  /* Lua function? */
          goto startfunc;  /* execute the callee */
        else {  /* C function? */
          lua_func_poscall(L, ci, n);  /* finish caller */
          goto ret;  /* caller returns after the tail call */
        }
      }
      vmcase(OP_RETURN) {
        StkId ra = RA(i);
        int n = GETARG_B(i) - 1;  /* number of results */
        if (n < 0)  /* not fixed? */
          n = cast_int(L->top.p - ra);  /* get what is available */
        if (TESTARG_k(i)) {  /* may there be open upvalues? */
          if (L->top.p < ci->top.p) L->top.p = ci->top.p;
          lua_func_closeupval(L, base);
        }
        L->top.p = ra + n;  /* set call for 'lua_func_poscall' */
        lua_func_poscall(L, ci, n);
        goto ret;
      }
      vmcase(OP_RETURN0) {
        int nres = get_nresults(ci->callstatus);
        L->ci = ci->previous;  /* back to caller */
        L->top.p = base - 1;
        for (; l_unlikely(nres > 0); nres--)
          setnilvalue(s2v(L->top.p++));  /* all results are nil */
        goto ret;
      }
      vmcase(OP_RETURN1) {
        int nres = get_nresults(ci->callstatus);
        L->ci = ci->previous;  /* back to caller */
        if (nres == 0)
          L->top.p = base - 1;  /* asked for no results */
        else {
          StkId ra = RA(i);
          setobjs2s(L, base - 1, ra);  /* at least this result */
          L->top.p = base;
          for (; l_unlikely(nres > 1); nres--)
            setnilvalue(s2v(L->top.p++));  /* complete missing results */
        }
       ret:  /* return from a Lua function */
        if (ci->callstatus & CIST_FRESH)
          return;  /* end this frame */
        else {
          ci = ci->previous;
          goto startfunc;  /* continue running caller in this frame */
        }
      }
      vmcase(OP_FORLOOP) {
        StkId ra = RA(i);
        TValue *idx = s2v(ra + 2);
        if (l_unlikely(!ttisnumber(idx))) {
          TValue n;
          if (!lua_value_strton(idx, &n)) {
            savestate(L, ci);
            lua_debug_forerror(L, idx, "control variable");
          }
          setobj(L, idx, &n);
        }
        if (forloop(L, ra))
          pc -= GETARG_Bx(i);  /* jump back */
        vmbreak;
      }
      vmcase(OP_FORPREP) {
        StkId ra = RA(i);
        savestate(L, ci);  /* in case of errors */
        if (forprep(L, ra))
          pc += GETARG_Bx(i) + 1;  /* skip the loop */
        vmbreak;
      }
      vmcase(OP_TFORCALL) {
        /* Call above the iterator, state, and private cursor. */
        StkId ra = RA(i);
        setobjs2s(L, ra + 3, ra);
        setobjs2s(L, ra + 4, ra + 1);
        setobjs2s(L, ra + 5, ra + 2);
        L->top.p = ra + 6;
        ProtectNT(lua_func_call(L, ra + 3, GETARG_C(i)));
        lua_assert(GETARG_A(*pc) == GETARG_A(i));  /* same iterator */
        i = *(pc++);  /* go to next instruction */
        lua_assert(GET_OPCODE(i) == OP_TFORLOOP);
        goto l_tforloop;
      }
      vmcase(OP_TFORLOOP) {
       l_tforloop: {
        StkId ra = RA(i);
        if (!ttisnil(s2v(ra + 3))) {
          setobjs2s(L, ra + 2, ra + 3);  /* save cursor before the body */
          pc -= GETARG_Bx(i);  /* jump back */
        }
        vmbreak;
      }}
      vmcase(OP_SETLIST) {
        StkId ra = RA(i);
        unsigned n = cast_uint(GETARG_vB(i));
        unsigned last = cast_uint(GETARG_vC(i));
        Table *h = hvalue(s2v(ra));
        if (n == 0)
          n = cast_uint(L->top.p - ra) - 1;  /* get up to the top */
        else
          L->top.p = ci->top.p;  /* correct top in case of emergency GC */
        last += n;
        if (TESTARG_k(i)) {
          last += cast_uint(GETARG_Ax(*pc)) * (MAXARG_vC + 1);
          pc++;
        }
        /* when 'n' is known, table should have proper size */
        if (last > h->asize) {  /* needs more space? */
          /* fixed-size sets should have space preallocated */
          lua_assert(GETARG_vB(i) == 0);
          lua_table_resizearray(L, h, last);  /* preallocate it at once */
        }
        for (; n > 0; n--) {
          TValue *val = s2v(ra + n);
          obj2arr(h, last - 1, val);
          last--;
          lua_gc_barrierback(L, obj2gco(h), val);
        }
        vmbreak;
      }
      vmcase(OP_CLOSURE) {
        StkId ra = RA(i);
        Proto *p = cl->p->p[GETARG_Bx(i)];
        halfProtect(pushclosure(L, p, cl->upvals, base, ra));
        checkGC(L, ra + 1);
        vmbreak;
      }
      vmcase(OP_GETGLOBAL) {
        TValue *ra = vRA(i);
        int index = globalindex(i, &pc);
        TString *name = tsvalue(&k[index]);
        if (tagisempty(lua_table_getstr(lua_state_globals(L), name, ra)))
          setnilvalue(ra);
        vmbreak;
      }
      vmcase(OP_SETGLOBAL) {
        Table *globals = lua_state_globals(L);
        TValue *ra = vRA(i);
        int index = globalindex(i, &pc);
        Protect(lua_table_set(L, globals, &k[index], ra));
        vmbreak;
      }
      vmcase(OP_EXTRAARG) {
        lua_assert(0);
        vmbreak;
      }
    }
  }
}

/* }================================================================== */
