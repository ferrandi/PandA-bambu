; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; Two circular buffers in one array that no pragma partitioned (the rows of a line buffer, shifted one after the
; other once the loop over the rows is unrolled). The data of both buffers becomes one global [2 x [8 x i16]], while
; the head indices, accessed with constant indices only, become two scalars that the promotion carries in registers.
; PASSES: staticFieldSplit,function(staticStatePromotion),verify
; EXPECT: @lb.f0 = internal global [2 x [8 x i16]] zeroinitializer, align 4
; EXPECT: @lb.f1.0 = internal global i32 0, align 4
; EXPECT: @lb.f1.1 = internal global i32 0, align 4
; EXPECT: %lb.f1.0.promoted = load i32, ptr @lb.f1.0
; EXPECT: %lb.f1.1.promoted = load i32, ptr @lb.f1.1
; EXPECT: getelementptr inbounds [2 x [8 x i16]], ptr @lb.f0, i32 0, i32 1, i32 %lb.f1.1
; EXPECT-NOT: @lb = internal
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.shift = type { [8 x i16], i32 }

@lb = internal global [2 x %struct.shift] zeroinitializer, align 4

declare i16 @_ZN10ac_channelIsE20_read_bambu_internalIsEEKT_v(ptr) #0
declare void @_ZN10ac_channelIsE21_write_bambu_internalIsEEbT_(ptr, i16) #0

define void @f(ptr %in, ptr %out) {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %v = call i16 @_ZN10ac_channelIsE20_read_bambu_internalIsEEKT_v(ptr %in)
  ; row 0
  %pp0 = getelementptr inbounds [2 x %struct.shift], ptr @lb, i32 0, i32 0, i32 1
  %p0 = load i32, ptr %pp0, align 4
  %d0 = getelementptr inbounds [2 x %struct.shift], ptr @lb, i32 0, i32 0, i32 0, i32 %p0
  %o0 = load i16, ptr %d0, align 2
  store i16 %v, ptr %d0, align 2
  %l0 = icmp eq i32 %p0, 7
  %q0 = add i32 %p0, 1
  %n0 = select i1 %l0, i32 0, i32 %q0
  store i32 %n0, ptr %pp0, align 4
  ; row 1, fed by row 0
  %pp1 = getelementptr inbounds [2 x %struct.shift], ptr @lb, i32 0, i32 1, i32 1
  %p1 = load i32, ptr %pp1, align 4
  %d1 = getelementptr inbounds [2 x %struct.shift], ptr @lb, i32 0, i32 1, i32 0, i32 %p1
  %o1 = load i16, ptr %d1, align 2
  store i16 %o0, ptr %d1, align 2
  %l1 = icmp eq i32 %p1, 7
  %q1 = add i32 %p1, 1
  %n1 = select i1 %l1, i32 0, i32 %q1
  store i32 %n1, ptr %pp1, align 4
  %s = add i16 %o0, %o1
  call void @_ZN10ac_channelIsE21_write_bambu_internalIsEEbT_(ptr %out, i16 %s)
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 64
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

attributes #0 = { nounwind memory(argmem: readwrite) }
