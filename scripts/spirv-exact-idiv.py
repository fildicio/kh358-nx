#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
"""Rewrites a SPIR-V module's integer divisions so that uam (deko3d's compiler) keeps them exact.

The Switch's GPU has no integer divide: uam lowers a division by a variable, and a remainder by
anything but a power of two, to one float reciprocal and a truncation, which is off by one when
the quotient lands on a whole number (6 / 3 = 1.9999 -> 1). The DS's rules need exact integers, so
every such OpUDiv/OpSDiv/OpUMod/OpSRem/OpSMod becomes a float estimate followed by integer
correction steps, all in plain SPIR-V. Divisions by a constant stay as they are: uam turns those
into an exact multiply-high.

    spirv-exact-idiv.py in.spv out.spv
"""

import struct
import sys

OP_TYPE_BOOL, OP_TYPE_INT, OP_TYPE_FLOAT = 20, 21, 22
OP_CONSTANT = 43
OP_FUNCTION = 54
OP_UDIV, OP_SDIV, OP_UMOD, OP_SREM, OP_SMOD = 134, 135, 137, 138, 139
OP_CONVERT_F_TO_U, OP_CONVERT_F_TO_S, OP_CONVERT_S_TO_F, OP_CONVERT_U_TO_F = 109, 110, 111, 112
OP_BITCAST, OP_COPY_OBJECT = 124, 83
OP_ISUB, OP_IADD, OP_IMUL, OP_FMUL, OP_FDIV = 130, 128, 132, 133, 136
OP_SELECT, OP_LOGICAL_NOT_EQUAL, OP_INOT_EQUAL = 169, 165, 171
OP_UGREATER_THAN_EQUAL, OP_SLESS_THAN = 174, 177
DIVISIONS = (OP_UDIV, OP_SDIV, OP_UMOD, OP_SREM, OP_SMOD)


def parse(words):
    out, i = [], 5
    while i < len(words):
        count = words[i] >> 16
        if count == 0:
            raise ValueError("bad SPIR-V: zero-length instruction")
        out.append([words[i] & 0xFFFF] + list(words[i + 1:i + count]))
        i += count
    return out


def encode(ins):
    return [((len(ins)) << 16) | ins[0]] + ins[1:]


class Module:
    def __init__(self, words):
        if words[0] != 0x07230203:
            raise ValueError("not SPIR-V (or not little-endian)")
        self.header = list(words[:5])
        self.ins = parse(words)

    def new_id(self):
        n = self.header[3]
        self.header[3] += 1
        return n

    def words(self):
        out = list(self.header)
        for ins in self.ins:
            out += encode(ins)
        return out


def rewrite(module):
    ins = module.ins
    types, consts = {}, {}  # id -> ('int', width, signed) / ('float', width) / ('bool',); id -> (type, value)
    for i in ins:
        if i[0] == OP_TYPE_INT:
            types[i[1]] = ('int', i[2], i[3])
        elif i[0] == OP_TYPE_FLOAT:
            types[i[1]] = ('float', i[2])
        elif i[0] == OP_TYPE_BOOL:
            types[i[1]] = ('bool',)
        elif i[0] == OP_CONSTANT:
            consts[i[2]] = (i[1], i[3])

    def is_pow2_const(ident):
        if ident not in consts:
            return False
        v = consts[ident][1]
        return v != 0 and (v & (v - 1)) == 0 and v < 0x80000000

    work = []
    for n, i in enumerate(ins):
        if i[0] not in DIVISIONS:
            continue
        rtype = types.get(i[1])
        if rtype is None or rtype[0] != 'int' or rtype[1] != 32:
            raise ValueError(f"division of a non-scalar or non-32-bit type (result type %{i[1]}): not handled")
        divisor = i[4]
        if i[0] in (OP_UDIV, OP_SDIV) and divisor in consts:
            continue  # uam's exact multiply-high
        if i[0] in (OP_UMOD, OP_SREM) and is_pow2_const(divisor):
            continue  # uam's exact mask
        work.append(n)
    if not work:
        return 0

    first_function = next(n for n, i in enumerate(ins) if i[0] == OP_FUNCTION)
    decls = []

    def find_type(kind):
        for ident, t in types.items():
            if t == kind:
                return ident
        ident = module.new_id()
        if kind[0] == 'int':
            decls.append([OP_TYPE_INT, ident, kind[1], kind[2]])
        elif kind[0] == 'float':
            decls.append([OP_TYPE_FLOAT, ident, kind[1]])
        else:
            decls.append([OP_TYPE_BOOL, ident])
        types[ident] = kind
        return ident

    U = find_type(('int', 32, 0))
    F = find_type(('float', 32))
    B = find_type(('bool',))

    def const(type_id, value):
        ident = module.new_id()
        decls.append([OP_CONSTANT, type_id, ident, value])
        return ident

    zero_u, one_u = const(U, 0), const(U, 1)
    one_f = const(F, 0x3F800000)

    for n in reversed(work):
        op, rtype, result, a, b = ins[n][:5]
        seq = []

        def emit(opcode, type_id, *operands):
            ident = module.new_id()
            seq.append([opcode, type_id, ident, *operands])
            return ident

        def as_u(value, type_id):
            return value if type_id == U else emit(OP_BITCAST, U, value)

        # the operands' own types: SPIR-V lets a division mix int and uint
        a_type = operand_type(ins, a, types, consts)
        b_type = operand_type(ins, b, types, consts)
        ua, ub = as_u(a, a_type), as_u(b, b_type)
        signed = op in (OP_SDIV, OP_SREM, OP_SMOD)
        if signed:
            a_neg = emit(OP_SLESS_THAN, B, ua, zero_u)
            b_neg = emit(OP_SLESS_THAN, B, ub, zero_u)
            ua = emit(OP_SELECT, U, a_neg, emit(OP_ISUB, U, zero_u, ua), ua)
            ub_abs = emit(OP_SELECT, U, b_neg, emit(OP_ISUB, U, zero_u, ub), ub)
        else:
            ub_abs = ub

        # |a| / |b| exactly: a float estimate, a second estimate from the remainder, then one step each way
        fb = emit(OP_CONVERT_U_TO_F, F, ub_abs)
        rb = emit(OP_FDIV, F, one_f, fb)
        q = emit(OP_CONVERT_F_TO_U, U, emit(OP_FMUL, F, emit(OP_CONVERT_U_TO_F, F, ua), rb))
        r = emit(OP_ISUB, U, ua, emit(OP_IMUL, U, q, ub_abs))
        q = emit(OP_IADD, U, q, emit(OP_CONVERT_F_TO_S, U, emit(OP_FMUL, F, emit(OP_CONVERT_S_TO_F, F, r), rb)))
        r = emit(OP_ISUB, U, ua, emit(OP_IMUL, U, q, ub_abs))
        neg = emit(OP_SLESS_THAN, B, r, zero_u)
        q = emit(OP_SELECT, U, neg, emit(OP_ISUB, U, q, one_u), q)
        r = emit(OP_SELECT, U, neg, emit(OP_IADD, U, r, ub_abs), r)
        over = emit(OP_UGREATER_THAN_EQUAL, B, r, ub_abs)
        q = emit(OP_SELECT, U, over, emit(OP_IADD, U, q, one_u), q)
        r = emit(OP_SELECT, U, over, emit(OP_ISUB, U, r, ub_abs), r)

        if op == OP_UDIV:
            value = q
        elif op == OP_UMOD:
            value = r
        elif op == OP_SDIV:  # truncated toward zero: negative when the signs differ
            flip = emit(OP_LOGICAL_NOT_EQUAL, B, a_neg, b_neg)
            value = emit(OP_SELECT, U, flip, emit(OP_ISUB, U, zero_u, q), q)
        elif op == OP_SREM:  # the dividend's sign
            value = emit(OP_SELECT, U, a_neg, emit(OP_ISUB, U, zero_u, r), r)
        else:  # OP_SMOD: the divisor's sign
            rem = emit(OP_SELECT, U, a_neg, emit(OP_ISUB, U, zero_u, r), r)
            fix = emit(OP_LOGICAL_NOT_EQUAL, B, a_neg, b_neg)
            nonzero = emit(OP_INOT_EQUAL, B, rem, zero_u)
            value = emit(OP_SELECT, U, fix, emit(OP_SELECT, U, nonzero, emit(OP_IADD, U, rem, ub), rem), rem)

        seq.append([OP_BITCAST if rtype != U else OP_COPY_OBJECT, rtype, result, value])
        ins[n:n + 1] = seq

    ins[first_function:first_function] = decls
    return len(work)


def operand_type(ins, ident, types, consts):
    if ident in consts:
        return consts[ident][0]
    for i in ins:
        # every instruction with a result type has it at [1] and the result id at [2]
        if len(i) > 2 and i[2] == ident and i[1] in types:
            return i[1]
    raise ValueError(f"no type for %{ident}")


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    data = open(sys.argv[1], 'rb').read()
    module = Module(struct.unpack(f'<{len(data) // 4}I', data))
    count = rewrite(module)
    words = module.words()
    open(sys.argv[2], 'wb').write(struct.pack(f'<{len(words)}I', *words))
    print(f"{sys.argv[1]}: {count} divisions made exact")


if __name__ == '__main__':
    main()
