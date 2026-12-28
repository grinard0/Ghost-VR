#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compiled GCN (gfx7) compute code on the Mac: gcn_run.py <in.s> <out.c> <name>.

in.s is the assembly gcn_cc.py keeps with GCN_ASM. out.c holds

    void <name>(const void *consts, int gx, int gy, int w, int h, unsigned long count[GCN_COUNTS]);

one thread group (one wave of 64: w x h threads) as the GPU runs it, each instruction over the 64 lanes under EXEC.
Constants are read through real pointers. Images are the test's own LOAD_host, LOAD1_host, SAMPLE_host and STORE_host, given the
T# as it is in the constants. count: what the wave issued (see NAMES). It knows the instructions our shaders use and
stops with an error at any other, so a new one can't pass unseen.
"""
import re, sys

NAMES = ["VALU", "SALU", "SMEM", "LOAD", "SAMPLE", "STORE"]

FBIN = {"add": "a + b", "sub": "a - b", "subrev": "b - a", "mul": "a * b", "min": "fminf(a, b)", "max": "fmaxf(a, b)",
        "mul_legacy": "a == 0 || b == 0 ? 0 : a * b", "max_legacy": "a >= b ? a : b", "min_legacy": "a < b ? a : b"}
FUN = {"rcp": "1.0f / a", "rsq": "1.0f / sqrtf(a)", "sqrt": "sqrtf(a)", "floor": "floorf(a)", "fract": "a - floorf(a)",
       "sin": "sinf(a * 6.28318530717958647692f)", "cos": "cosf(a * 6.28318530717958647692f)", "log": "log2f(a)", "exp": "exp2f(a)"}
FTRI = {"mad": "a * b + c", "med3": "fmaxf(fminf(a, b), fminf(fmaxf(a, b), c))", "max3": "fmaxf(fmaxf(a, b), c)",
        "min3": "fminf(fminf(a, b), c)"}
CMP = {"eq": "==", "lg": "!=", "ne": "!=", "lt": "<", "le": "<=", "gt": ">", "ge": ">="}


def split(ops):
    out, depth, cur = [], 0, ""
    for ch in ops:
        depth += ch == "["
        depth -= ch == "]"
        if ch == "," and not depth:
            out.append(cur.strip())
            cur = ""
        else:
            cur += ch
    return out + [cur.strip()] if cur.strip() else out


def rng(o):  # register, first number
    m = re.fullmatch(r"([sv])\[(\d+):(\d+)\]", o) or re.fullmatch(r"([sv])(\d+)", o)
    if not m:
        raise SystemExit("gcn_run: register %r" % o)
    return m.group(1), int(m.group(2))


def const(o):
    if re.fullmatch(r"-?\d+\.\d+(e-?\d+)?", o):
        return "fbits(%sf)" % o
    if re.fullmatch(r"-?(0x[0-9a-f]+|\d+)", o):
        return "(u32)%s" % o
    return None


def u(o, off=0):  # a 32-bit operand, lane l
    if o in ("vcc", "vcc_lo", "vcc_hi"):
        return "(u32)(vcc >> %d)" % (32 if o == "vcc_hi" else 0)
    c = const(o)
    if c:
        return c
    k, n = rng(o)
    return "V[%d][l]" % (n + off) if k == "v" else "S[%d]" % (n + off)


def f(o):  # a float operand with its signs
    neg = o.startswith("-") and not const(o)
    o = o[1:] if neg else o
    a = o.startswith("|")
    e = "bitsf(%s)" % u(o.strip("|"))
    e = "fabsf(%s)" % e if a else e
    return "(-%s)" % e if neg else e


def q(o):  # 64 bits, scalar
    if o == "vcc":
        return "vcc"
    if o == "exec":
        return "exec"
    if const(o):
        return "(u64)(s64)%s" % o
    k, n = rng(o)
    return "Q(%d)" % n


def setq(o, e):
    if o in ("vcc", "exec"):
        return "%s = %s;" % (o, e)
    return "{ u64 t_ = %s; S[%d] = (u32)t_, S[%d] = (u32)(t_ >> 32); }" % (e, rng(o)[1], rng(o)[1] + 1)


def ins(op, ops, mods):
    lanes = "for (int l = 0; l < 64; l++) if (exec >> l & 1) "
    base = re.sub(r"_e(32|64)$", "", op)
    # -- vector
    if op.startswith("v_"):
        out = mods.get("out", "%s")
        dst = lambda e: lanes + "V[%d][l] = %s;" % (rng(ops[0])[1], e)
        fdst = lambda e: dst("fbits(%s)" % (out % e))
        m = re.fullmatch(r"v_(\w+)_f32", base)
        n = m.group(1) if m else None
        if n in FBIN:
            return 0, lanes + "{ float a = %s, b = %s; V[%d][l] = fbits(%s); }" % (f(ops[1]), f(ops[2]), rng(ops[0])[1], out % ("(%s)" % FBIN[n]))
        if n in FUN:
            return 0, lanes + "{ float a = %s; V[%d][l] = fbits(%s); }" % (f(ops[1]), rng(ops[0])[1], out % ("(%s)" % FUN[n]))
        if n in FTRI:
            return 0, lanes + "{ float a = %s, b = %s, c = %s; V[%d][l] = fbits(%s); }" % (f(ops[1]), f(ops[2]), f(ops[3]), rng(ops[0])[1], out % ("(%s)" % FTRI[n]))
        if n == "mac":
            return 0, fdst("(%s * %s + %s)" % (f(ops[1]), f(ops[2]), f(ops[0])))
        if n in ("madak", "madmk"):  # a * b + K; a * K + b: the operands are printed in that order
            return 0, fdst("(%s * %s + %s)" % (f(ops[1]), f(ops[2]), f(ops[3])))
        if base == "v_mov_b32":
            return 0, dst(u(ops[1]))
        if base == "v_cndmask_b32":
            a, b = (("fbits(%s)" % f(o)) if o[0] in "-|" and not const(o) else u(o) for o in ops[1:3])
            return 0, dst("(%s >> l & 1) ? %s : %s" % (q(ops[3]), b, a))
        if base in ("v_add_i32", "v_sub_i32", "v_subrev_i32"):
            a, b = u(ops[2]), u(ops[3])
            e = {"add": "(u64)a + b", "sub": "(u64)a - b", "subrev": "(u64)b - a"}[base[2:-4]]
            return 0, "{ u64 co = 0; " + lanes + "{ u32 a = %s, b = %s; u64 r = %s; V[%d][l] = (u32)r; co |= (r >> 32 & 1) << l; } %s }" % (
                a, b, e, rng(ops[0])[1], setq(ops[1], "co"))
        if base in ("v_min_i32", "v_max_i32"):
            return 0, dst("(s32)%s %s (s32)%s ? %s : %s" % (u(ops[1]), "<" if "min" in base else ">", u(ops[2]), u(ops[1]), u(ops[2])))
        if base == "v_cvt_f32_i32":
            return 0, fdst("(float)(s32)%s" % u(ops[1]))
        if base == "v_cvt_i32_f32":
            return 0, dst("(u32)toint(truncf(%s))" % f(ops[1]))
        if base == "v_cvt_flr_i32_f32":
            return 0, dst("(u32)toint(floorf(%s))" % f(ops[1]))
        if base == "v_readfirstlane_b32":
            return 0, "{ int l = exec ? __builtin_ctzll(exec) : 0; S[%d] = %s; }" % (rng(ops[0])[1], u(ops[1]))
        m = re.fullmatch(r"v_cmp_(\w+)_(f32|i32|u32|u64)", base)
        if m and m.group(1) in CMP:
            t = m.group(2)
            if t == "u64":
                lane = lambda o: "(u64)(s64)%s" % o if const(o) else "((u64)%s << 32 | %s)" % (u(o, 1), u(o))
                a, b = lane(ops[1]), lane(ops[2])
            else:
                a, b = (f(o) if t == "f32" else "(%s)%s" % ("s32" if t == "i32" else "u32", u(o)) for o in ops[1:3])
            if m.group(1) == "lg" and t == "f32":
                e = "(%s < %s || %s > %s)" % (a, b, a, b)
            else:
                e = "%s %s %s" % (a, CMP[m.group(1)], b)
            return 0, "{ u64 r = 0; " + lanes + "r |= (u64)(%s) << l; %s }" % (e, setq(ops[0], "r"))
    # -- images
    if op.startswith("image_"):
        d, a, t = rng(ops[0])[1], rng(ops[1])[1], "(const int *)&S[%d]" % rng(ops[2])[1]
        mask, one = int(mods["dmask"], 16), "1d" in mods.get("dim", "") or ops[1][1] != "["
        keep = [i for i in range(4) if mask >> i & 1]
        take = " ".join("V[%d][l] = fbits(c[%d]);" % (d + k, i) for k, i in enumerate(keep))
        if op == "image_load" and one:
            return 3, lanes + "V[%d][l] = fbits(gcn_load1(%s, (s32)V[%d][l]));" % (d, t, a)
        if op == "image_load":
            return 3, lanes + "{ float c[4]; gcn_load(c, %s, (s32)V[%d][l], (s32)V[%d][l]); %s }" % (t, a, a + 1, take)
        if op == "image_sample_lz":
            return 4, lanes + "{ float c[4]; gcn_sample(c, %s, (const int *)&S[%d], bitsf(V[%d][l]), bitsf(V[%d][l])); %s }" % (
                t, rng(ops[3])[1], a, a + 1, take)
        if op == "image_store" and mask == 15:
            return 5, lanes + "{ float c[4] = {bitsf(V[%d][l]), bitsf(V[%d][l]), bitsf(V[%d][l]), bitsf(V[%d][l])}; gcn_store(c, %s, (s32)V[%d][l], (s32)V[%d][l]); }" % (
                d, d + 1, d + 2, d + 3, t, a, a + 1)
    # -- scalar
    m = re.fullmatch(r"s_load_dword(?:x(\d+))?", op)
    if m:
        o = ops[2] if const(ops[2]) else None
        if o:
            return 2, "memcpy(&%s, (const char *)Q(%d) + %s * 4ul, %d);" % (
                "vcc" if ops[0] == "vcc" else "S[%d]" % rng(ops[0])[1], rng(ops[1])[1], o, 4 * int(m.group(1) or 1))
    if op in ("s_waitcnt", "s_nop", "s_inst_prefetch"):
        return None, ""
    if op == "s_endpgm":
        return 1, "return;"
    m = re.fullmatch(r"s_c?branch(?:_(\w+))?", op)
    if m:
        c = {None: "1", "scc0": "!scc", "scc1": "scc", "execz": "!exec", "execnz": "exec != 0", "vccz": "!vcc", "vccnz": "vcc != 0"}[m.group(1)]
        return 1, "if (%s) goto %s;" % (c, ops[0].strip(".").replace(".", "_"))
    m = re.fullmatch(r"s_cmp_(\w+)_([iu])32", op)
    if m:
        t = "s32" if m.group(2) == "i" else "u32"
        return 1, "scc = (%s)%s %s (%s)%s;" % (t, u(ops[0]), CMP[m.group(1)], t, u(ops[1]))
    if op.endswith("_saveexec_b64"):
        e = {"s_and": "%s & old", "s_andn2": "%s & ~old", "s_or": "%s | old", "s_xor": "%s ^ old"}[op[:-13]]
        return 1, "{ u64 old = exec, src = %s; exec = %s; scc = exec != 0; %s }" % (q(ops[1]), e % "src", setq(ops[0], "old"))
    m = re.fullmatch(r"s_(and|or|xor|andn2|orn2|nor|nand|xnor)_b64", op)
    if m:
        e = {"and": "a & b", "or": "a | b", "xor": "a ^ b", "andn2": "a & ~b", "orn2": "a | ~b", "nor": "~(a | b)",
             "nand": "~(a & b)", "xnor": "~(a ^ b)"}[m.group(1)]
        return 1, "{ u64 a = %s, b = %s, r = %s; scc = r != 0; %s }" % (q(ops[1]), q(ops[2]), e, setq(ops[0], "r"))
    if op == "s_mov_b64":
        return 1, setq(ops[0], q(ops[1]))
    if op == "s_not_b64":
        return 1, "{ u64 r = ~%s; scc = r != 0; %s }" % (q(ops[1]), setq(ops[0], "r"))
    if op == "s_cselect_b64":
        return 1, "{ u64 r = scc ? %s : %s; %s }" % (q(ops[1]), q(ops[2]), setq(ops[0], "r"))
    if op == "s_lshl_b64":
        return 1, "{ u64 r = %s << (%s & 63); scc = r != 0; %s }" % (q(ops[1]), u(ops[2]), setq(ops[0], "r"))
    one = {"s_mov_b32": "a", "s_brev_b32": "brev(a)"}
    if op in one and ops[0][0] == "s":
        return 1, "{ u32 a = %s; S[%d] = %s; }" % (u(ops[1]), rng(ops[0])[1], one[op])
    two = {"s_add_i32": ("a + b", "((s32)(a ^ r) & (s32)(b ^ r)) < 0"), "s_sub_i32": ("a - b", "((s32)(a ^ b) & (s32)(a ^ r)) < 0"),
           "s_add_u32": ("a + b", "r < a"), "s_sub_u32": ("a - b", "a < b"),
           "s_addc_u32": ("a + b + (scc != 0)", "((u64)a + b + (scc != 0)) >> 32 != 0"),
           "s_and_b32": ("a & b", "r != 0"), "s_or_b32": ("a | b", "r != 0"), "s_lshl_b32": ("a << (b & 31)", "r != 0"),
           "s_ashr_i32": ("(u32)((s32)a >> (b & 31))", "r != 0"), "s_lshr_b32": ("a >> (b & 31)", "r != 0"),
           "s_min_i32": ("(s32)a < (s32)b ? a : b", "(s32)a < (s32)b"), "s_max_i32": ("(s32)a > (s32)b ? a : b", "(s32)a > (s32)b"),
           "s_mul_i32": ("a * b", "scc"), "s_cselect_b32": ("scc ? a : b", "scc")}
    if op in two and ops[0][0] == "s":
        e, c = two[op]
        return 1, "{ u32 a = %s, b = %s, r = %s; scc = %s; S[%d] = r; }" % (u(ops[1]), u(ops[2]), e, c, rng(ops[0])[1])
    raise SystemExit("gcn_run: don't know %s %s" % (op, ", ".join(ops)))


def main(src, dst, name):
    body, on = [], False
    for line in open(src):
        line = line.split(";")[0].rstrip()
        s = line.strip()
        if re.fullmatch(r"\w+_main:", s):
            on = True
            continue
        if s.startswith(".Lfunc_end"):
            break
        if not on or not s or s.startswith(".cfi"):
            continue
        m = re.fullmatch(r"\.(L\w+):", s)
        if m:
            body.append("%s:;" % m.group(1))
            continue
        op, _, rest = s.partition("\t") if "\t" in s else s.partition(" ")
        mods = {}
        for k, e in (("mul:2", "(%s * 2)"), ("mul:4", "(%s * 4)"), ("div:2", "(%s * 0.5f)")):
            if rest.endswith(" " + k) or " %s " % k in rest:
                mods["out"], rest = e, rest.replace(" " + k, "")
        if re.search(r" clamp\b", rest):
            mods["out"] = "sat(%s)" % mods.get("out", "%s")
            rest = re.sub(r" clamp\b", "", rest)
        m = re.search(r" dmask:(\S+)", rest)
        if m:
            mods["dmask"], rest = m.group(1), rest[:m.start()]
        kind, c = ins(op, split(rest), mods)
        body.append(("  " if kind is None else "  n[%d]++; " % kind) + c)
    if not body:
        raise SystemExit("gcn_run: no code in %s" % src)
    open(dst, "w").write("""/* generated by tools/gcn_run.py from %s - do not edit */
#include <math.h>
#include <string.h>
typedef unsigned int u32; typedef int s32; typedef unsigned long long u64; typedef long long s64;
void gcn_load(float c[4], const int *t, int x, int y);
float gcn_load1(const int *t, int x);
void gcn_sample(float c[4], const int *t, const int *s, float u, float v);
void gcn_store(const float c[4], const int *t, int x, int y);
static inline u32 fbits(float f) { u32 b; memcpy(&b, &f, 4); return b; }
static inline float bitsf(u32 b) { float f; memcpy(&f, &b, 4); return f; }
static inline float sat(float f) { return f > 0 ? f < 1 ? f : 1 : 0; }
static inline s32 toint(float f) { return f != f ? 0 : f >= 2147483648.0f ? 0x7fffffff : f <= -2147483648.0f ? (s32)0x80000000u : (s32)f; }
static inline u32 brev(u32 a) { return __builtin_bitreverse32(a); }
#define Q(r) ((u64)S[(r) + 1] << 32 | S[r])
void %s(const void *consts, int gx, int gy, int w, int h, unsigned long n[6]) {
  u32 S[128], V[256][64];
  u64 vcc = 0, exec = w * h >= 64 ? ~0ull : (1ull << (w * h)) - 1;
  int scc = 0;
  (void)h, (void)scc, (void)vcc;
  memset(S, 0xa5, sizeof S), memset(V, 0xa5, sizeof V); /* nothing may be read before it is written */
  S[0] = (u32)(u64)consts, S[1] = (u32)((u64)consts >> 32), S[2] = (u32)gx, S[3] = (u32)gy;
  for (int l = 0; l < 64; l++)
    V[0][l] = (u32)(l %% w), V[1][l] = (u32)(l / w);
%s
}
""" % (src.split("/")[-1], name, "\n".join(body)))


if __name__ == "__main__":
    main(*sys.argv[1:4])
