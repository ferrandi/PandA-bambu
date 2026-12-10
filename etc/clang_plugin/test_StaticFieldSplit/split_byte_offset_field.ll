; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; static struct { char buf[8]; char head; int arr[4]; } s[4]; as clang 19 leaves it: s[0].head is reached through the
; byte offset 8 (an i8 GEP), whose source type also matches the first leaf, the char array. The offset is mapped
; through the layout: s[0].head goes to the head field (a scalar, being accessed with constant indices only), never
; to buf[8], which would be the storage of s[1].buf[0].
; PASSES: staticFieldSplit,verify
; EXPECT: @s.f0 = internal global [4 x [8 x i8]] zeroinitializer
; EXPECT: @s.f1.0 = internal global i8 0
; EXPECT: @s.f2 = internal global [4 x [4 x i32]] zeroinitializer
; EXPECT: store i8 3, ptr @s.f1.0
; EXPECT: load i8, ptr @s.f1.0
; EXPECT-NOT: i32 0, i32 0, i32 8
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.S = type { [8 x i8], i8, [4 x i32] }

@s = internal global [4 x %struct.S] zeroinitializer, align 4

define i8 @f(i32 %i, i32 %j, i32 %k, i8 %v) {
entry:
  store i8 3, ptr getelementptr inbounds (i8, ptr @s, i32 8), align 4
  %b = getelementptr inbounds [4 x %struct.S], ptr @s, i32 0, i32 %i, i32 0, i32 %j
  store i8 %v, ptr %b, align 1
  %a = getelementptr inbounds [4 x %struct.S], ptr @s, i32 0, i32 %k, i32 2, i32 %j
  %x = load i32, ptr %a, align 4
  %x1 = add i32 %x, 1
  store i32 %x1, ptr %a, align 4
  %h = load i8, ptr getelementptr inbounds (i8, ptr @s, i32 8), align 4
  ret i8 %h
}
