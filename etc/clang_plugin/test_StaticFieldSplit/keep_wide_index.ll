; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; An i64 index of s.b known to be non-negative in 64 bits, but -1 once the GEP truncates it to the 32-bit index width:
; the read is s.b[-1], that is s.a[3]. The index must be known not to be negative at the width the GEP uses it.
; PASSES: staticFieldSplit,verify
; EXPECT: @s = internal global %struct.S
; EXPECT-NOT: @s.f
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
