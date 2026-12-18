; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; StaticFieldSplitPass: the globals it must leave as they are.

; CASE: keep_folded_back_index
; struct S { int a[4]; int b[4]; int n; }; int *e = s.a + 4; return e[-k]; as LLVM folds it: the constant folder turns
; s.a + 4 into &s.b[0], and the read becomes s.b[-k], a negative index into s.b that reads s.a[4 - k]. s.a ends right
; before s.b with an element of the same type, so an index of s.b not known to be non-negative leaves the global
; alone.
; PASSES: staticFieldSplit,verify
; EXPECT: @s = internal global %struct.S
; EXPECT-IMPLICIT-NOT: @s.f
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.S = type { [4 x i32], [4 x i32], i32 }

@s = internal global %struct.S { [4 x i32] [i32 1, i32 2, i32 3, i32 4], [4 x i32] [i32 5, i32 6, i32 7, i32 8], i32 0 }, align 4

define void @put(i32 %i, i32 %v) {
entry:
  %pb = getelementptr inbounds %struct.S, ptr @s, i32 0, i32 1, i32 %i
  %b = load i32, ptr %pb, align 4
  %b1 = add i32 %b, %v
  store i32 %b1, ptr %pb, align 4
  %pn = getelementptr inbounds %struct.S, ptr @s, i32 0, i32 2
  %n = load i32, ptr %pn, align 4
  %n1 = add i32 %n, %v
  store i32 %n1, ptr %pn, align 4
  ret void
}

define i32 @last(i32 %k) {
entry:
  %neg = sub i32 0, %k
  %pe = getelementptr inbounds %struct.S, ptr @s, i32 0, i32 1, i32 %neg
  %r = load i32, ptr %pe, align 4
  ret i32 %r
}

; CASE: keep_folded_back_index_only
; struct S { int a[4]; int b[4]; int n; }; int *e = s.a + 4; return e[-k]; as LLVM folds it: the constant folder turns
; s.a + 4 into &s.b[0], and the read becomes s.b[-k], a negative index into s.b that reads s.a[4 - k]. s.a ends right
; before s.b with an element of the same type, so an index of s.b not known to be non-negative leaves the global
; alone. The index of s.b in @put is known to be non-negative here, so only the read of @last keeps the global.
; PASSES: staticFieldSplit,verify
; EXPECT: @s = internal global %struct.S
; EXPECT-IMPLICIT-NOT: @s.f
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.S = type { [4 x i32], [4 x i32], i32 }

@s = internal global %struct.S { [4 x i32] [i32 1, i32 2, i32 3, i32 4], [4 x i32] [i32 5, i32 6, i32 7, i32 8], i32 0 }, align 4

define void @put(i8 %i8, i32 %v) {
entry:
  %i = zext i8 %i8 to i32
  %pb = getelementptr inbounds %struct.S, ptr @s, i32 0, i32 1, i32 %i
  %b = load i32, ptr %pb, align 4
  %b1 = add i32 %b, %v
  store i32 %b1, ptr %pb, align 4
  %pn = getelementptr inbounds %struct.S, ptr @s, i32 0, i32 2
  %n = load i32, ptr %pn, align 4
  %n1 = add i32 %n, %v
  store i32 %n1, ptr %pn, align 4
  ret void
}

define i32 @last(i32 %k) {
entry:
  %neg = sub i32 0, %k
  %pe = getelementptr inbounds %struct.S, ptr @s, i32 0, i32 1, i32 %neg
  %r = load i32, ptr %pe, align 4
  ret i32 %r
}

; CASE: keep_one_past_end
; struct S { int a[4]; int b[4]; int n; }; static struct S s; int *e = s.a + 4; return e[-k]; as clang 19 leaves it.
; The address s.a + 4, a byte offset of 16, is also the start of s.b: e[-k] reads s.a[4 - k], which mapping e onto
; s.b would turn into s.b[-k]. A first index not known to be non-negative from such an address leaves the global
; alone.
; PASSES: staticFieldSplit,verify
; EXPECT: @s = internal global %struct.S
; EXPECT-IMPLICIT-NOT: @s.f
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.S = type { [4 x i32], [4 x i32], i32 }

@s = internal global %struct.S { [4 x i32] [i32 1, i32 2, i32 3, i32 4], [4 x i32] [i32 5, i32 6, i32 7, i32 8], i32 0 }, align 4

define void @put(i32 %i, i32 %v) {
entry:
  %pb = getelementptr inbounds %struct.S, ptr @s, i32 0, i32 1, i32 %i
  %b = load i32, ptr %pb, align 4
  %b1 = add i32 %b, %v
  store i32 %b1, ptr %pb, align 4
  %n = load i32, ptr getelementptr inbounds (i8, ptr @s, i32 32), align 4
  %n1 = add i32 %n, %v
  store i32 %n1, ptr getelementptr inbounds (i8, ptr @s, i32 32), align 4
  ret void
}

define i32 @last(i32 %k) {
entry:
  %neg = sub i32 0, %k
  %pe = getelementptr inbounds i32, ptr getelementptr inbounds (i8, ptr @s, i32 16), i32 %neg
  %r = load i32, ptr %pe, align 4
  ret i32 %r
}

; CASE: keep_one_past_end_only
; struct S { int a[4]; int b[4]; int n; }; static struct S s; int *e = s.a + 4; return e[-k]; as clang 19 leaves it.
; The address s.a + 4, a byte offset of 16, is also the start of s.b: e[-k] reads s.a[4 - k], which mapping e onto
; s.b would turn into s.b[-k]. A first index not known to be non-negative from such an address leaves the global
; alone. The index of s.b in @put is known to be non-negative here, so only the read of @last keeps the global.
; PASSES: staticFieldSplit,verify
; EXPECT: @s = internal global %struct.S
; EXPECT-IMPLICIT-NOT: @s.f
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.S = type { [4 x i32], [4 x i32], i32 }

@s = internal global %struct.S { [4 x i32] [i32 1, i32 2, i32 3, i32 4], [4 x i32] [i32 5, i32 6, i32 7, i32 8], i32 0 }, align 4

define void @put(i8 %i8, i32 %v) {
entry:
  %i = zext i8 %i8 to i32
  %pb = getelementptr inbounds %struct.S, ptr @s, i32 0, i32 1, i32 %i
  %b = load i32, ptr %pb, align 4
  %b1 = add i32 %b, %v
  store i32 %b1, ptr %pb, align 4
  %n = load i32, ptr getelementptr inbounds (i8, ptr @s, i32 32), align 4
  %n1 = add i32 %n, %v
  store i32 %n1, ptr getelementptr inbounds (i8, ptr @s, i32 32), align 4
  ret void
}

define i32 @last(i32 %k) {
entry:
  %neg = sub i32 0, %k
  %pe = getelementptr inbounds i32, ptr getelementptr inbounds (i8, ptr @s, i32 16), i32 %neg
  %r = load i32, ptr %pe, align 4
  ret i32 %r
}

; CASE: keep_whole_and_escape
; Globals that must stay as they are: a struct copied as a whole (@copied), a field whose address goes to a call
; (@escaped), an address chosen by a select (@selected), an external global (@external), and a struct of one field
; (@single, nothing to split), and a global reached through a variable byte offset (@bytes: generic address
; arithmetic, not an index into its char array).
; PASSES: staticFieldSplit,verify
; EXPECT: @copied = internal global %struct.pair zeroinitializer
; EXPECT: @escaped = internal global %struct.pair zeroinitializer
; EXPECT: @selected = internal global %struct.pair zeroinitializer
; EXPECT: @external = global %struct.pair zeroinitializer
; EXPECT: @single = internal global [4 x %struct.one] zeroinitializer
; EXPECT: @bytes = internal global %struct.bytes zeroinitializer
; EXPECT-IMPLICIT-NOT: .f0
; EXPECT-IMPLICIT-NOT: .f1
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

; CASE: keep_wide_index
; An i64 index of s.b known to be non-negative in 64 bits, but -1 once the GEP truncates it to the 32-bit index width:
; the read is s.b[-1], that is s.a[3]. The index must be known not to be negative at the width the GEP uses it.
; PASSES: staticFieldSplit,verify
; EXPECT: @s = internal global %struct.S
; EXPECT-IMPLICIT-NOT: @s.f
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

; CASE: keep_union
; union U { struct { int a[2]; int n; } s; int w[3]; }; int *p = u.w; ... p[i]: the LLVM type of the union is only
; its struct member, but u.w[2] is u.s.n. Splitting the struct would make p[2] read past u.s.a. A global that holds a
; union is left alone.
; PASSES: staticFieldSplit,verify
; EXPECT: @u = internal global %union.U
; EXPECT-IMPLICIT-NOT: @u.f
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.anon = type { [2 x i32], i32 }
%union.U = type { %struct.anon }

@u = internal global %union.U zeroinitializer, align 4

define i32 @f(i32 %i, i32 %v) {
entry:
  store i32 %v, ptr getelementptr inbounds (%union.U, ptr @u, i32 0, i32 0, i32 1), align 4
  %m = and i32 %i, 1
  %pa = getelementptr [2 x i32], ptr @u, i32 0, i32 %m
  store i32 5, ptr %pa, align 4
  %pw = getelementptr i32, ptr @u, i32 %i
  %w = load i32, ptr %pw, align 4
  ret i32 %w
}

; CASE: keep_union_initialized
; keep_union.ll with the union initialized, as clang 19 leaves it: the global has a literal struct type, which
; names no union, and its accesses are byte offsets and an i32 index. A global of literal struct type, the type clang
; gives to an initialized union, is left alone.
; PASSES: staticFieldSplit,verify
; EXPECT: @u2 = internal global { { [2 x i32], i32 } }
; EXPECT-IMPLICIT-NOT: @u2.f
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
