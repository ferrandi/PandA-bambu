; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; StaticStatePromotionPass with typed pointers, as bambu has clang up to 16 emit them (run with LLVM 16 with
; -opaque-pointers=0, as bambu runs it).

; CASE: promote_typed_pointers
; A bank of a partitioned array, reached through a constant GEP of its singleton wrappers, and a float static
; accessed as i32 through a bitcast. Both are carried in registers across the loop, whose channel read (a seam) only
; accesses its argument (argmemonly). A static accessed both as i32 and as float stays in memory. The stores of the
; loop go with its loads, so a store left in the output is the one on the exit.
; PASSES: function(staticStatePromotion),verify
; EXPECT: %w.promoted = load i16,
; EXPECT: %f.promoted = load i32,
; EXPECT: store i32 %fn,
; EXPECT: store i16 %n,
; EXPECT-IMPLICIT-NOT: %a = load
; EXPECT-IMPLICIT-NOT: %fb = load
; EXPECT-IMPLICIT-NOT: m.promoted
%struct.fx = type { i16 }

@w = internal global [1 x %struct.fx] zeroinitializer, align 2
@f = internal global float 0.000000e+00, align 4
@m = internal global float 0.000000e+00, align 4

declare i16 @_ZN10ac_channelIsE20_read_bambu_internalIsEEKT_v(i16*) #0

define void @top(i16* %in) nounwind {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %v = call i16 @_ZN10ac_channelIsE20_read_bambu_internalIsEEKT_v(i16* %in)
  %a = load i16, i16* getelementptr inbounds ([1 x %struct.fx], [1 x %struct.fx]* @w, i32 0, i32 0, i32 0), align 2
  %n = add i16 %a, %v
  store i16 %n, i16* getelementptr inbounds ([1 x %struct.fx], [1 x %struct.fx]* @w, i32 0, i32 0, i32 0), align 2
  %fp = bitcast float* @f to i32*
  %fb = load i32, i32* %fp, align 4
  %fn = xor i32 %fb, 1
  store i32 %fn, i32* %fp, align 4
  %mi = load i32, i32* bitcast (float* @m to i32*), align 4
  %mf = load float, float* @m, align 4
  %mg = fadd float %mf, 1.000000e+00
  store float %mg, float* @m, align 4
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 64
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

attributes #0 = { argmemonly nounwind }

; CASE: promote_loop_nest_typed
; promote_loop_nest of promote.ll with typed pointers, as bambu has clang up to 16 emit it: the counter is loaded
; before the nest and stored back after it, nothing is stored at the end of a row.
; PASSES: function(staticStatePromotion),verify
; EXPECT: %cnt = phi i32 [ %cnt.promoted, %entry ]
; EXPECT-IMPLICIT-NOT: %c = load
; EXPECT-BLOCK: exit store i32 %c1,
; EXPECT-NOT-BLOCK: outer.latch store
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

@cnt = internal global i32 0, align 4

declare i16 @_ZN10ac_channelIsE20_read_bambu_internalIsEEKT_v(i16*) #0
declare void @_ZN10ac_channelIsE21_write_bambu_internalIsEEbT_(i16*, i16) #0

define void @f(i16* %in, i16* %out) {
entry:
  br label %outer

outer:
  %i = phi i32 [ 0, %entry ], [ %i.next, %outer.latch ]
  br label %inner

inner:
  %j = phi i32 [ 0, %outer ], [ %j.next, %inner ]
  %v = call i16 @_ZN10ac_channelIsE20_read_bambu_internalIsEEKT_v(i16* %in)
  %v32 = zext i16 %v to i32
  %c = load i32, i32* @cnt, align 4
  %c1 = add i32 %c, %v32
  store i32 %c1, i32* @cnt, align 4
  %o = trunc i32 %c1 to i16
  call void @_ZN10ac_channelIsE21_write_bambu_internalIsEEbT_(i16* %out, i16 %o)
  %j.next = add nuw nsw i32 %j, 1
  %jd = icmp eq i32 %j.next, 8
  br i1 %jd, label %outer.latch, label %inner

outer.latch:
  %i.next = add nuw nsw i32 %i, 1
  %id = icmp eq i32 %i.next, 8
  br i1 %id, label %exit, label %outer

exit:
  ret void
}

attributes #0 = { nounwind argmemonly }
