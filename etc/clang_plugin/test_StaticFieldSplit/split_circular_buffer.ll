; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; A bank of a line buffer after CSROA: a circular buffer { [8 x fx], i32 } (data and head index) wrapped in singleton
; arrays. The head index gets a global of its own, a scalar, and the data a global of its own; the promotion that
; follows carries the head index in a register across the loop, so only the data accesses stay in memory.
; PASSES: staticFieldSplit,function(staticStatePromotion),verify
; EXPECT: @lb0.f0_0_0 = internal global [1 x [1 x [8 x i16]]] zeroinitializer, align 4
; EXPECT: @lb0.f1.0.0 = internal global i32 0, align 4
; EXPECT: %lb0.f1.0.0.promoted = load i32, ptr @lb0.f1.0.0
; EXPECT: getelementptr inbounds [1 x [1 x [8 x i16]]], ptr @lb0.f0_0_0, i32 0, i32 0, i32 0, i32 %lb0.f1.0.0
; EXPECT-NOT: @lb0 = internal
; EXPECT-NOT: %p = load
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.fx = type { %struct.iv }
%struct.iv = type { i16 }
%struct.shift = type { [8 x %struct.fx], i32 }

@lb0 = internal global [1 x [1 x %struct.shift]] zeroinitializer, align 4

declare i16 @_ZN10ac_channelIsE20_read_bambu_internalIsEEKT_v(ptr) #0
declare void @_ZN10ac_channelIsE21_write_bambu_internalIsEEbT_(ptr, i16) #0

define void @f(ptr %in, ptr %out) {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %v = call i16 @_ZN10ac_channelIsE20_read_bambu_internalIsEEKT_v(ptr %in)
  %p = load i32, ptr getelementptr inbounds ([1 x [1 x %struct.shift]], ptr @lb0, i32 0, i32 0, i32 0, i32 1), align 4
  %d = getelementptr inbounds [1 x [1 x %struct.shift]], ptr @lb0, i32 0, i32 0, i32 0, i32 0, i32 %p, i32 0, i32 0
  %old = load i16, ptr %d, align 2
  store i16 %v, ptr %d, align 2
  %last = icmp eq i32 %p, 7
  %p1 = add i32 %p, 1
  %p.next = select i1 %last, i32 0, i32 %p1
  store i32 %p.next, ptr getelementptr inbounds ([1 x [1 x %struct.shift]], ptr @lb0, i32 0, i32 0, i32 0, i32 1), align 4
  call void @_ZN10ac_channelIsE21_write_bambu_internalIsEEbT_(ptr %out, i16 %old)
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 64
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

attributes #0 = { nounwind memory(argmem: readwrite) }
