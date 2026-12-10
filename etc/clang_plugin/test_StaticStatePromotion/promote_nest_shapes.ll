; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; Two other nests promoted as a whole. In @seq the outer loop holds two inner loops one after the other, both updating
; @a: it is carried through both and stored once after the nest. In @early the inner loop can leave the whole nest
; (a read of 0 stops the stream): @b is stored back on both exits of the nest, and nowhere inside it.
; PASSES: function(staticStatePromotion),verify
; EXPECT: phi i32 [ %a.promoted, %entry ]
; EXPECT: phi i32 [ %b.promoted, %entry ]
; EXPECT-BLOCK: exit store i32 %a2, ptr @a
; EXPECT-NOT-BLOCK: first store
; EXPECT-NOT-BLOCK: second store
; EXPECT-NOT-BLOCK: outer.latch store
; EXPECT-BLOCK: done store i32 %b1, ptr @b
; EXPECT-BLOCK: stop store i32 %b1, ptr @b
; EXPECT-NOT-BLOCK: row.latch store
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

@a = internal global i32 0, align 4
@b = internal global i32 0, align 4

declare i16 @_ZN10ac_channelIsE20_read_bambu_internalIsEEKT_v(ptr) #0
declare void @_ZN10ac_channelIsE21_write_bambu_internalIsEEbT_(ptr, i16) #0

define void @seq(ptr %in, ptr %out) {
entry:
  br label %outer

outer:
  %i = phi i32 [ 0, %entry ], [ %i.next, %outer.latch ]
  br label %first

first:
  %j = phi i32 [ 0, %outer ], [ %j.next, %first ]
  %v = call i16 @_ZN10ac_channelIsE20_read_bambu_internalIsEEKT_v(ptr %in)
  %v32 = zext i16 %v to i32
  %a0 = load i32, ptr @a, align 4
  %a1 = add i32 %a0, %v32
  store i32 %a1, ptr @a, align 4
  %j.next = add nuw nsw i32 %j, 1
  %jd = icmp eq i32 %j.next, 4
  br i1 %jd, label %second.pre, label %first

second.pre:
  br label %second

second:
  %k = phi i32 [ 0, %second.pre ], [ %k.next, %second ]
  %a3 = load i32, ptr @a, align 4
  %a2 = mul i32 %a3, 3
  store i32 %a2, ptr @a, align 4
  %o = trunc i32 %a2 to i16
  call void @_ZN10ac_channelIsE21_write_bambu_internalIsEEbT_(ptr %out, i16 %o)
  %k.next = add nuw nsw i32 %k, 1
  %kd = icmp eq i32 %k.next, 4
  br i1 %kd, label %outer.latch, label %second

outer.latch:
  %i.next = add nuw nsw i32 %i, 1
  %id = icmp eq i32 %i.next, 8
  br i1 %id, label %exit, label %outer

exit:
  ret void
}

define void @early(ptr %in, ptr %out) {
entry:
  br label %row

row:
  %r = phi i32 [ 0, %entry ], [ %r.next, %row.latch ]
  br label %col

col:
  %c = phi i32 [ 0, %row ], [ %c.next, %col.latch ]
  %v = call i16 @_ZN10ac_channelIsE20_read_bambu_internalIsEEKT_v(ptr %in)
  %zero = icmp eq i16 %v, 0
  %v32 = zext i16 %v to i32
  %b0 = load i32, ptr @b, align 4
  %b1 = add i32 %b0, %v32
  store i32 %b1, ptr @b, align 4
  br i1 %zero, label %stop, label %col.latch

col.latch:
  %o = trunc i32 %b1 to i16
  call void @_ZN10ac_channelIsE21_write_bambu_internalIsEEbT_(ptr %out, i16 %o)
  %c.next = add nuw nsw i32 %c, 1
  %cd = icmp eq i32 %c.next, 8
  br i1 %cd, label %row.latch, label %col

row.latch:
  %r.next = add nuw nsw i32 %r, 1
  %rd = icmp eq i32 %r.next, 8
  br i1 %rd, label %done, label %row

stop:
  ret void

done:
  ret void
}

attributes #0 = { nounwind memory(argmem: readwrite) }
