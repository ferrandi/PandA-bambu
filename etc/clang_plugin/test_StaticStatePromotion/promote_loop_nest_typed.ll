; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; promote_loop_nest.ll with typed pointers, as bambu has clang up to 16 emit it: the counter is loaded before the nest
; and stored back after it, nothing is stored at the end of a row (LLVM 16 reads the file as opaque pointers).
; PASSES: function(staticStatePromotion),verify
; EXPECT: %cnt = phi i32 [ %cnt.promoted, %entry ]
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
