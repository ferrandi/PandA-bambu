; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; StaticFieldSplitPass with typed pointers, as bambu has clang up to 16 emit them: the globals it splits.

; CASE: split_circular_buffer_typed
; The bank of split_circular_buffer.ll with typed pointers, as bambu has clang up to 16 emit it: the head index
; through a constant GEP, the data through a GEP and a bitcast of the element to its value (LLVM 16 reads the file
; as opaque pointers, where the bitcast is a no-op cast).
; PASSES: staticFieldSplit,verify
; EXPECT: @lb0.f0_0 = internal global [1 x [8 x i16]] zeroinitializer, align 4
; EXPECT: @lb0.f1.0 = internal global i32 0, align 4
; EXPECT: @lb0.f1.0, align 4
; EXPECT-IMPLICIT-NOT: @lb0, i32
; EXPECT-IMPLICIT-NOT: @lb0 = internal
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.fx = type { i16 }
%struct.shift = type { [8 x %struct.fx], i32 }

@lb0 = internal global [1 x %struct.shift] zeroinitializer, align 4

define i16 @shift(i16 %v) {
entry:
  %p = load i32, i32* getelementptr inbounds ([1 x %struct.shift], [1 x %struct.shift]* @lb0, i32 0, i32 0, i32 1), align 4
  %e = getelementptr inbounds [1 x %struct.shift], [1 x %struct.shift]* @lb0, i32 0, i32 0, i32 0, i32 %p
  %d = bitcast %struct.fx* %e to i16*
  %old = load i16, i16* %d, align 2
  store i16 %v, i16* %d, align 2
  %last = icmp eq i32 %p, 7
  %p1 = add i32 %p, 1
  %p.next = select i1 %last, i32 0, i32 %p1
  store i32 %p.next, i32* getelementptr inbounds ([1 x %struct.shift], [1 x %struct.shift]* @lb0, i32 0, i32 0, i32 1), align 4
  ret i16 %old
}

; CASE: split_byte_array_masked_typed
; keep_byte_walk_typed with the index masked to the bounds of g.a (i & 3): known to stay in g.a, it is split.
; PASSES: staticFieldSplit,verify
; EXPECT: @g.f0 = internal global [4 x i8]
; EXPECT: @g.f1 = internal global [4 x i8]
; EXPECT-IMPLICIT-NOT: @g = internal
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.S = type { [4 x i8], [4 x i8] }

@g = internal global %struct.S { [4 x i8] c"\01\02\03\04", [4 x i8] c"\05\06\07\08" }, align 16

define i32 @readbyte(i32 %i, i32 %x) {
entry:
  %t = trunc i32 %x to i8
  store i8 %t, i8* getelementptr inbounds (%struct.S, %struct.S* @g, i32 0, i32 1, i32 0), align 4
  %m = and i32 %i, 3
  %p = getelementptr %struct.S, %struct.S* @g, i32 0, i32 0, i32 %m
  %v = load i8, i8* %p, align 1
  %r = zext i8 %v to i32
  ret i32 %r
}
