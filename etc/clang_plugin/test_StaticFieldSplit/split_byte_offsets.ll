; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; The same circular buffer as LLVM 19 leaves it: the head index reached through a byte offset (i8 GEP), the data
; through a GEP whose source type is the array of the field. Both are mapped onto the type of the global.
; PASSES: staticFieldSplit,verify
; EXPECT: @lb0.f0 = internal global [8 x i16] zeroinitializer, align 4
; EXPECT: @lb0.f1 = internal global i32 0, align 4
; EXPECT: load i32, ptr @lb0.f1, align 4
; EXPECT: getelementptr inbounds [8 x i16], ptr @lb0.f0, i32 0, i32 %p
; EXPECT-NOT: @lb0 = internal
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.shift = type { [8 x i16], i32 }

@lb0 = internal global %struct.shift zeroinitializer, align 4

define i16 @shift(i16 %v) {
entry:
  %pp = getelementptr inbounds i8, ptr @lb0, i32 16
  %p = load i32, ptr %pp, align 4
  %d = getelementptr inbounds [8 x i16], ptr @lb0, i32 0, i32 %p
  %old = load i16, ptr %d, align 2
  store i16 %v, ptr %d, align 2
  %last = icmp eq i32 %p, 7
  %p1 = add i32 %p, 1
  %p.next = select i1 %last, i32 0, i32 %p1
  store i32 %p.next, ptr %pp, align 4
  ret i16 %old
}
