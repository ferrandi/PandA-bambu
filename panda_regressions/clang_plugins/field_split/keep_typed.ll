; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; StaticFieldSplitPass with typed pointers, as bambu has clang up to 16 emit them: the globals it must leave as
; they are.

; CASE: keep_folded_back_index_typed
; struct S { int a[4]; int b[4]; int n; }; int *e = s.a + 4; return e[-k]; as LLVM folds it: the constant folder turns
; s.a + 4 into &s.b[0], and the read becomes s.b[-k], a negative index into s.b that reads s.a[4 - k]. s.a ends right
; before s.b with an element of the same type, so an index of s.b not known to be non-negative leaves the global
; alone.
; Typed pointers, as bambu has clang up to 16 emit them.
; PASSES: staticFieldSplit,verify
; EXPECT: @s = internal global %struct.S
; EXPECT-IMPLICIT-NOT: @s.f
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.S = type { [4 x i32], [4 x i32], i32 }

@s = internal global %struct.S { [4 x i32] [i32 1, i32 2, i32 3, i32 4], [4 x i32] [i32 5, i32 6, i32 7, i32 8], i32 0 }, align 4

define void @put(i32 %i, i32 %v) {
entry:
  %pb = getelementptr inbounds %struct.S, %struct.S* @s, i32 0, i32 1, i32 %i
  %b = load i32, i32* %pb, align 4
  %b1 = add i32 %b, %v
  store i32 %b1, i32* %pb, align 4
  %pn = getelementptr inbounds %struct.S, %struct.S* @s, i32 0, i32 2
  %n = load i32, i32* %pn, align 4
  %n1 = add i32 %n, %v
  store i32 %n1, i32* %pn, align 4
  ret void
}

define i32 @last(i32 %k) {
entry:
  %neg = sub i32 0, %k
  %pe = getelementptr inbounds %struct.S, %struct.S* @s, i32 0, i32 1, i32 %neg
  %r = load i32, i32* %pe, align 4
  ret i32 %r
}

; CASE: keep_folded_back_index_only_typed
; struct S { int a[4]; int b[4]; int n; }; int *e = s.a + 4; return e[-k]; as LLVM folds it: the constant folder turns
; s.a + 4 into &s.b[0], and the read becomes s.b[-k], a negative index into s.b that reads s.a[4 - k]. s.a ends right
; before s.b with an element of the same type, so an index of s.b not known to be non-negative leaves the global
; alone. The index of s.b in @put is known to be non-negative here, so only the read of @last keeps the global.
; Typed pointers, as bambu has clang up to 16 emit them.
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
  %pb = getelementptr inbounds %struct.S, %struct.S* @s, i32 0, i32 1, i32 %i
  %b = load i32, i32* %pb, align 4
  %b1 = add i32 %b, %v
  store i32 %b1, i32* %pb, align 4
  %pn = getelementptr inbounds %struct.S, %struct.S* @s, i32 0, i32 2
  %n = load i32, i32* %pn, align 4
  %n1 = add i32 %n, %v
  store i32 %n1, i32* %pn, align 4
  ret void
}

define i32 @last(i32 %k) {
entry:
  %neg = sub i32 0, %k
  %pe = getelementptr inbounds %struct.S, %struct.S* @s, i32 0, i32 1, i32 %neg
  %r = load i32, i32* %pe, align 4
  ret i32 %r
}

; CASE: keep_union_typed
; keep_union.ll with typed pointers: the global holds a union and is left alone.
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
  store i32 %v, i32* getelementptr inbounds (%union.U, %union.U* @u, i32 0, i32 0, i32 1), align 4
  %pw = getelementptr %union.U, %union.U* @u, i32 0, i32 0, i32 0, i32 %i
  %w = load i32, i32* %pw, align 4
  ret i32 %w
}
