; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; The window of a line buffer after CSROA: each cell of the partitioned static array is a bank of its own, the
; element wrapped in singleton types, accessed through zero-offset GEPs. At every iteration the window shifts
; (w0 = w1, w1 = input). Both banks are carried in registers, and so is @half, a 32-bit static accessed only as its
; first 16 bits. The stores of the loop go with its loads, so a store left in the output is the one on the exit.
; PASSES: function(staticStatePromotion),verify
; EXPECT: %w0.promoted = load i16, ptr @w0
; EXPECT: %w1.promoted = load i16, ptr @w1
; EXPECT: store i16 %v, ptr @w1
; EXPECT: store i16 %w1, ptr @w0
; EXPECT-NOT: %a = load
; EXPECT-NOT: %b = load
; EXPECT: %half.promoted = load i16, ptr @half
; EXPECT-NOT: %h = load
; EXPECT: store i16 %s, ptr @half
%struct.fx = type { i16 }

@w0 = internal global [1 x %struct.fx] zeroinitializer, align 2
@w1 = internal global [1 x %struct.fx] zeroinitializer, align 2
@half = internal global i32 0, align 4

declare i16 @_ZN10ac_channelIsE20_read_bambu_internalIsEEKT_v(ptr) #0
declare void @_ZN10ac_channelIsE21_write_bambu_internalIsEEbT_(ptr, i16) #0

define void @f(ptr %in, ptr %out) {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %v = call i16 @_ZN10ac_channelIsE20_read_bambu_internalIsEEKT_v(ptr %in)
  %p0 = getelementptr inbounds [1 x %struct.fx], ptr @w0, i32 0, i32 0, i32 0
  %p1 = getelementptr inbounds [1 x %struct.fx], ptr @w1, i32 0, i32 0, i32 0
  %a = load i16, ptr %p0, align 2
  %b = load i16, ptr %p1, align 2
  store i16 %b, ptr %p0, align 2
  store i16 %v, ptr %p1, align 2
  %h = load i16, ptr @half, align 4
  %s0 = add i16 %a, %b
  %s = add i16 %s0, %h
  store i16 %s, ptr @half, align 4
  call void @_ZN10ac_channelIsE21_write_bambu_internalIsEEbT_(ptr %out, i16 %s)
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 64
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

attributes #0 = { nounwind memory(argmem: readwrite) }
