; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; The same struct as keep_one_past_end.ll, with s.b reached through its byte offset (16) and an index known to be
; non-negative (a zero-extended value): that can only be s.b[j], so the global is split.
; PASSES: staticFieldSplit,verify
; EXPECT: @s.f1 = internal global [4 x i32] [i32 5, i32 6, i32 7, i32 8]
; EXPECT: @s.f2 = internal global i32 0
; EXPECT: getelementptr inbounds [4 x i32], ptr @s.f1, i32 0, i32 %j
; EXPECT-NOT: @s = internal
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.S = type { [4 x i32], [4 x i32], i32 }

@s = internal global %struct.S { [4 x i32] [i32 1, i32 2, i32 3, i32 4], [4 x i32] [i32 5, i32 6, i32 7, i32 8], i32 0 }, align 4

define i32 @get(i8 %j8) {
entry:
  %j = zext i8 %j8 to i32
  %pb = getelementptr inbounds i32, ptr getelementptr inbounds (i8, ptr @s, i32 16), i32 %j
  %b = load i32, ptr %pb, align 4
  %n = load i32, ptr getelementptr inbounds (i8, ptr @s, i32 32), align 4
  %r = add i32 %b, %n
  store i32 %r, ptr getelementptr inbounds (i8, ptr @s, i32 32), align 4
  ret i32 %r
}
