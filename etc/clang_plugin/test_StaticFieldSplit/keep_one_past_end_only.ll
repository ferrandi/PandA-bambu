; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; struct S { int a[4]; int b[4]; int n; }; static struct S s; int *e = s.a + 4; return e[-k]; as clang 19 leaves it.
; The address s.a + 4, a byte offset of 16, is also the start of s.b: e[-k] reads s.a[4 - k], which mapping e onto
; s.b would turn into s.b[-k]. A first index not known to be non-negative from such an address leaves the global
; alone. The index of s.b in @put is known to be non-negative here, so only the read of @last keeps the global.
; PASSES: staticFieldSplit,verify
; EXPECT: @s = internal global %struct.S
; EXPECT-NOT: @s.f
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
