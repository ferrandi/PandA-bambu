; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; StaticFieldSplitPass with typed pointers, on what only typed pointers tell apart (LLVM 13 to 15, and LLVM 16 with
; -opaque-pointers=0, as bambu runs it): the globals it must leave as they are.

; CASE: keep_byte_walk_typed
; struct S { unsigned char a[4], b[4]; }; ((unsigned char *)&g)[i] reads the bytes of the whole object, as C and C++
; allow for a character type, and with typed pointers LLVM folds it into the same GEP as g.a[i]. i = 4 reads g.b[0]:
; a variable index of an array of bytes that is not the whole global, not known to stay in it, leaves it alone.
; PASSES: staticFieldSplit,verify
; EXPECT: @g = internal global %struct.S
; EXPECT-IMPLICIT-NOT: @g.f
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.S = type { [4 x i8], [4 x i8] }

@g = internal global %struct.S { [4 x i8] c"\01\02\03\04", [4 x i8] c"\05\06\07\08" }, align 16

define i32 @readbyte(i32 %i, i32 %x) {
entry:
  %t = trunc i32 %x to i8
  store i8 %t, i8* getelementptr inbounds (%struct.S, %struct.S* @g, i32 0, i32 1, i32 0), align 4
  %p = getelementptr %struct.S, %struct.S* @g, i32 0, i32 0, i32 %i
  %v = load i8, i8* %p, align 1
  %r = zext i8 %v to i32
  ret i32 %r
}

; CASE: keep_byte_walk_offset_typed
; struct T { int n; unsigned char a[4], b[4]; }; ((unsigned char *)&g + 4)[i], folded into the GEP of g.a[i]: i = 4
; reads g.b[0].
; PASSES: staticFieldSplit,verify
; EXPECT: @g = internal global %struct.T
; EXPECT-IMPLICIT-NOT: @g.f
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.T = type { i32, [4 x i8], [4 x i8] }

@g = internal global %struct.T { i32 0, [4 x i8] c"\01\02\03\04", [4 x i8] c"\05\06\07\08" }, align 16

define i32 @readbyte(i32 %i, i32 %x) {
entry:
  %t = trunc i32 %x to i8
  store i8 %t, i8* getelementptr inbounds (%struct.T, %struct.T* @g, i32 0, i32 2, i32 0), align 4
  %p = getelementptr %struct.T, %struct.T* @g, i32 0, i32 1, i32 %i
  %v = load i8, i8* %p, align 1
  %r = zext i8 %v to i32
  ret i32 %r
}

; CASE: keep_byte_walk_element_typed
; struct U { unsigned char a[4]; int n; } g[2]; ((unsigned char *)&g[1])[i], folded into the GEP of g[1].a[i]: i = 4
; reads the first byte of g[1].n.
; PASSES: staticFieldSplit,verify
; EXPECT: @g = internal global [2 x %struct.U]
; EXPECT-IMPLICIT-NOT: @g.f
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.U = type { [4 x i8], i32 }

@g = internal global [2 x %struct.U] zeroinitializer, align 16

define i32 @readbyte(i32 %i, i32 %x) {
entry:
  store i32 %x, i32* getelementptr inbounds ([2 x %struct.U], [2 x %struct.U]* @g, i32 0, i32 1, i32 1), align 4
  %p = getelementptr [2 x %struct.U], [2 x %struct.U]* @g, i32 0, i32 1, i32 0, i32 %i
  %v = load i8, i8* %p, align 1
  %r = zext i8 %v to i32
  ret i32 %r
}
