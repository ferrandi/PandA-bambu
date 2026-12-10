; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; The alignment of an access is only kept as far as the new layout guarantees it: s[i].a is 16-byte aligned in
; [4 x { i64, i64 }] (stride 16), s.a[i] only 8-byte aligned in [4 x i64] (stride 8).
; PASSES: staticFieldSplit,verify
; EXPECT: @s.f0 = internal global [4 x i64] zeroinitializer, align 16
; EXPECT: load i64, ptr %0, align 8
; EXPECT: store i64 %y, ptr %1, align 8
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.P = type { i64, i64 }

@s = internal global [4 x %struct.P] zeroinitializer, align 16

define i64 @f(i32 %i) {
entry:
  %pa = getelementptr inbounds [4 x %struct.P], ptr @s, i32 0, i32 %i, i32 0
  %pb = getelementptr inbounds [4 x %struct.P], ptr @s, i32 0, i32 %i, i32 1
  %x = load i64, ptr %pa, align 16
  %y = add i64 %x, 1
  store i64 %y, ptr %pb, align 8
  ret i64 %x
}
