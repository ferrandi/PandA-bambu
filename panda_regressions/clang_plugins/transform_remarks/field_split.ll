; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; Remarks of StaticFieldSplitPass (-panda-transform-remarks): why a static record is not split into one global per
; field. The output IR is the one of the same cases without remarks, in field_split/keep.ll and ir_bounds.ll.

; CASE: remark_whole_and_escape
; A struct copied as a whole (@copied), a field whose address goes to a call (@escaped), an address chosen by a
; select (@selected), a variable byte offset (@bytes). No remark for an external global (@external, not a candidate)
; nor for a struct of one field (@single, nothing to split).
; PASSES: staticFieldSplit,verify
; ARGS: -panda-transform-remarks
; EXPECT: @copied = internal global %struct.pair zeroinitializer
; EXPECT: @escaped = internal global %struct.pair zeroinitializer
; EXPECT: @selected = internal global %struct.pair zeroinitializer
; EXPECT: @bytes = internal global %struct.bytes zeroinitializer
; EXPECT-IMPLICIT-NOT: .f0
; EXPECT-STDERR: remark: static-field-split: in function 'f': static 'copied' is not split into one object per field: a record in it is read or written as a whole
; EXPECT-STDERR: remark: static-field-split: in function 'f': static 'escaped' is not split into one object per field: it is passed to 'use'
; EXPECT-STDERR: remark: static-field-split: in function 'f': static 'selected' is not split into one object per field: its address is merged with other pointers
; EXPECT-STDERR: remark: static-field-split: in function 'f': static 'bytes' is not split into one object per field: a variable byte offset is added to its address
; EXPECT-STDERR-IMPLICIT-NOT: 'external'
; EXPECT-STDERR-IMPLICIT-NOT: 'single'
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.pair = type { i32, i32 }
%struct.one = type { i32 }
%struct.bytes = type { [8 x i8], i32 }

@copied = internal global %struct.pair zeroinitializer, align 4
@escaped = internal global %struct.pair zeroinitializer, align 4
@selected = internal global %struct.pair zeroinitializer, align 4
@external = global %struct.pair zeroinitializer, align 4
@single = internal global [4 x %struct.one] zeroinitializer, align 4
@bytes = internal global %struct.bytes zeroinitializer, align 4

declare void @use(ptr)

define i32 @f(i1 %c, i32 %k) {
entry:
  %whole = load %struct.pair, ptr @copied, align 4
  %a = extractvalue %struct.pair %whole, 0
  store i32 %a, ptr getelementptr inbounds (%struct.pair, ptr @copied, i32 0, i32 1), align 4
  call void @use(ptr getelementptr inbounds (%struct.pair, ptr @escaped, i32 0, i32 1))
  %b = load i32, ptr @escaped, align 4
  %ps = select i1 %c, ptr @selected, ptr getelementptr inbounds (%struct.pair, ptr @selected, i32 0, i32 1)
  %s = load i32, ptr %ps, align 4
  %e = load i32, ptr getelementptr inbounds (%struct.pair, ptr @external, i32 0, i32 1), align 4
  %po = getelementptr inbounds [4 x %struct.one], ptr @single, i32 0, i32 %k, i32 0
  %o = load i32, ptr %po, align 4
  %pby = getelementptr inbounds i8, ptr @bytes, i32 %k
  %by = load i8, ptr %pby, align 1
  %bw = load i32, ptr getelementptr inbounds (%struct.bytes, ptr @bytes, i32 0, i32 1), align 4
  %bz = zext i8 %by to i32
  %r0 = add i32 %b, %s
  %r1 = add i32 %r0, %e
  %r2 = add i32 %r1, %o
  %r3 = add i32 %r2, %bz
  %r = add i32 %r3, %bw
  ret i32 %r
}

; CASE: remark_ir_bounds
; LLVM IR input (-panda-static-field-split-ir-bounds): the index of data is not known to stay in data.
; PASSES: staticFieldSplit,verify
; ARGS: -panda-static-field-split-ir-bounds -panda-transform-remarks
; EXPECT: @w = internal global %struct.R
; EXPECT-IMPLICIT-NOT: @w.f
; EXPECT-STDERR: remark: static-field-split: in function 'add': static 'w' is not split into one object per field: an index of an array field is not known to stay in that array
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.R = type { [8 x i32], i32, i32 }

@w = internal global %struct.R zeroinitializer, align 4

define i32 @add(i32 %v) {
entry:
  %h = load i32, ptr getelementptr inbounds (%struct.R, ptr @w, i32 0, i32 1), align 4
  %pd = getelementptr inbounds %struct.R, ptr @w, i32 0, i32 0, i32 %h
  %old = load i32, ptr %pd, align 4
  store i32 %v, ptr %pd, align 4
  %h1 = add i32 %h, 1
  %wrap = icmp eq i32 %h1, 8
  %hn = select i1 %wrap, i32 0, i32 %h1
  store i32 %hn, ptr getelementptr inbounds (%struct.R, ptr @w, i32 0, i32 1), align 4
  %s = load i32, ptr getelementptr inbounds (%struct.R, ptr @w, i32 0, i32 2), align 4
  %s1 = add i32 %s, %v
  %s2 = sub i32 %s1, %old
  store i32 %s2, ptr getelementptr inbounds (%struct.R, ptr @w, i32 0, i32 2), align 4
  ret i32 %s2
}

; CASE: remark_ir_bounds_wrapping_root
; LLVM IR input: the index of the whole global, in a GEP that is not inbounds, may wrap around the address space.
; PASSES: staticFieldSplit,verify
; ARGS: -panda-static-field-split-ir-bounds -panda-transform-remarks
; EXPECT: @g = internal global [2 x %P]
; EXPECT-IMPLICIT-NOT: @g.f
; EXPECT-STDERR: remark: static-field-split: in function 'get': static 'g' is not split into one object per field: an index of the object, in an address computation that is not inbounds, is not known to stay in it
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%P = type { i32, i32 }

@g = internal global [2 x %P] [%P { i32 10, i32 11 }, %P { i32 20, i32 21 }], align 4

define i32 @get(i32 %k) {
entry:
  %pa = getelementptr [2 x %P], ptr @g, i32 0, i32 %k, i32 0
  %a = load i32, ptr %pa, align 4
  %b = load i32, ptr getelementptr inbounds ([2 x %P], ptr @g, i32 0, i32 1, i32 1), align 4
  %r = add i32 %a, %b
  ret i32 %r
}

; CASE: remark_back_index
; An index of s.b that may be negative once truncated to the index width: s.b[-1] is s.a[3].
; PASSES: staticFieldSplit,verify
; ARGS: -panda-transform-remarks
; EXPECT: @s = internal global %struct.S
; EXPECT-IMPLICIT-NOT: @s.f
; EXPECT-STDERR: static 's' is not split into one object per field: a variable index of an array field may be negative and reach back into an earlier field
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.S = type { [4 x i32], [4 x i32], i32 }

@s = internal global %struct.S { [4 x i32] [i32 1, i32 2, i32 3, i32 4], [4 x i32] [i32 5, i32 6, i32 7, i32 8], i32 0 }, align 4

define i32 @get(i64 %x) {
entry:
  %k = or i64 %x, 4294967295
  %k2 = and i64 %k, 8589934591
  %p = getelementptr [4 x i32], ptr getelementptr (i8, ptr @s, i32 16), i32 0, i64 %k2
  %a = load i32, ptr %p, align 4
  store i32 1, ptr @s, align 4
  store i32 1, ptr getelementptr (i8, ptr @s, i32 32), align 4
  ret i32 %a
}

; CASE: remark_split_silent
; A record that is split gives no remark.
; PASSES: staticFieldSplit,verify
; ARGS: -panda-transform-remarks
; EXPECT: @p.f0
; EXPECT-STDERR-NOT: remark:
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.pair = type { i32, i32 }

@p = internal global %struct.pair zeroinitializer, align 4

define i32 @f(i32 %v) {
entry:
  %a = load i32, ptr @p, align 4
  store i32 %v, ptr getelementptr inbounds (%struct.pair, ptr @p, i32 0, i32 1), align 4
  ret i32 %a
}

; CASE: remark_union
; A global that holds a union is left alone: the remark says why, at its first use.
; PASSES: staticFieldSplit,verify
; ARGS: -panda-transform-remarks
; EXPECT: @u = internal global %union.U
; EXPECT-IMPLICIT-NOT: @u.f
; EXPECT-STDERR: remark: static-field-split: in function 'f': static 'u' is not split into one object per field: it holds a union, whose members overlap
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.anon = type { [2 x i32], i32 }
%union.U = type { %struct.anon }

@u = internal global %union.U zeroinitializer, align 4

define i32 @f(i32 %i, i32 %v) {
entry:
  store i32 %v, ptr getelementptr inbounds (%union.U, ptr @u, i32 0, i32 0, i32 1), align 4
  %pw = getelementptr i32, ptr @u, i32 %i
  %w = load i32, ptr %pw, align 4
  ret i32 %w
}

; CASE: remark_union_access
; A record without a union, reached through a GEP over a union type: another member may see the same bytes.
; PASSES: staticFieldSplit,verify
; ARGS: -panda-transform-remarks
; EXPECT: @s = internal global %struct.pair
; EXPECT-IMPLICIT-NOT: @s.f
; EXPECT-STDERR: remark: static-field-split: in function 'f': static 's' is not split into one object per field: it is accessed through a union, whose members overlap
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.pair = type { i32, i32 }
%union.V = type { %struct.pair }

@s = internal global %struct.pair zeroinitializer, align 4

define i32 @f(i32 %v) {
entry:
  store i32 %v, ptr getelementptr inbounds (%struct.pair, ptr @s, i32 0, i32 1), align 4
  %p = getelementptr inbounds %union.V, ptr @s, i32 0, i32 0, i32 1
  %w = load i32, ptr %p, align 4
  ret i32 %w
}

; CASE: remark_literal_array_silent
; static const unsigned char tab[64] = {8, 7, 6, 6, 5, 5, 5, 5}: clang gives it a literal struct type, an array of
; the given values and an array of zeros. It is left whole, as every literal struct, but it has no field to split: no
; remark.
; PASSES: staticFieldSplit,verify
; ARGS: -panda-transform-remarks
; EXPECT: @tab = internal constant <{ [8 x i8], [56 x i8] }>
; EXPECT-STDERR-NOT: remark:
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

@tab = internal constant <{ [8 x i8], [56 x i8] }> <{ [8 x i8] c"\08\07\06\06\05\05\05\05", [56 x i8] zeroinitializer }>, align 1

define i32 @top(i32 %i) {
entry:
  %m = and i32 %i, 63
  %p = getelementptr inbounds [64 x i8], ptr @tab, i32 0, i32 %m
  %v = load i8, ptr %p, align 1
  %r = zext i8 %v to i32
  ret i32 %r
}

; CASE: remark_literal_union
; An initialized union, which clang 19 gives a literal struct type: the remark says the type does not tell the fields
; apart, not that it holds a union.
; PASSES: staticFieldSplit,verify
; ARGS: -panda-transform-remarks
; EXPECT: @u2 = internal global { { [2 x i32], i32 } }
; EXPECT-STDERR: static 'u2' is not split into one object per field: it holds a literal struct type, as clang gives to an initialized union or to an aggregate initialized in parts
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

@u2 = internal global { { [2 x i32], i32 } } { { [2 x i32], i32 } { [2 x i32] [i32 1, i32 2], i32 3 } }, align 4

define i32 @g(i32 %i, i32 %v) {
entry:
  store i32 %v, ptr getelementptr inbounds (i8, ptr @u2, i32 8), align 4
  %pw = getelementptr i32, ptr @u2, i32 %i
  %w = load i32, ptr %pw, align 4
  ret i32 %w
}

; CASE: remark_whole_copy_wide
; t = s for struct { int a, b; }, which InstCombine turns into one i64 load and one i64 store: the record is read and
; written as a whole.
; PASSES: staticFieldSplit,verify
; ARGS: -panda-transform-remarks
; EXPECT: @s = internal global %struct.pair
; EXPECT: @t = internal global %struct.pair
; EXPECT-STDERR: static 's' is not split into one object per field: a record in it is read or written as a whole
; EXPECT-STDERR: static 't' is not split into one object per field: a record in it is read or written as a whole
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.pair = type { i32, i32 }

@s = internal global %struct.pair zeroinitializer, align 4
@t = internal global %struct.pair zeroinitializer, align 4

define i32 @f(i32 %x) {
entry:
  %a = load i32, ptr @s, align 4
  %a1 = add i32 %a, %x
  store i32 %a1, ptr @s, align 4
  %b = load i32, ptr getelementptr inbounds (%struct.pair, ptr @s, i32 0, i32 1), align 4
  %b1 = xor i32 %b, %x
  store i32 %b1, ptr getelementptr inbounds (%struct.pair, ptr @s, i32 0, i32 1), align 4
  %w = load i64, ptr @s, align 4
  store i64 %w, ptr @t, align 4
  %ta = load i32, ptr @t, align 4
  %tb = load i32, ptr getelementptr inbounds (%struct.pair, ptr @t, i32 0, i32 1), align 4
  %r = add i32 %ta, %tb
  ret i32 %r
}

; CASE: remark_beyond_object
; Pointer arithmetic over the whole record, &s + k: it leaves the object, which has no array around it.
; PASSES: staticFieldSplit,verify
; ARGS: -panda-transform-remarks
; EXPECT: @s = internal global %struct.pair
; EXPECT-STDERR: static 's' is not split into one object per field: pointer arithmetic moves its address beyond the whole object
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.pair = type { i32, i32 }

@s = internal global %struct.pair zeroinitializer, align 4

define i32 @f(i32 %k) {
entry:
  store i32 1, ptr getelementptr inbounds (%struct.pair, ptr @s, i32 0, i32 1), align 4
  %p = getelementptr %struct.pair, ptr @s, i32 %k, i32 0
  %v = load i32, ptr %p, align 4
  ret i32 %v
}
