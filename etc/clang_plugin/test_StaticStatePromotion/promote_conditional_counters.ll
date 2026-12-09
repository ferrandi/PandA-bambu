; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; A stream loop keeps a position in two statics, as the hls4ml line buffers do: x is advanced on every iteration, y
; only when x wraps. Both are carried in registers across the loop, loaded once before it and stored on its exit;
; the channel read and write cannot reach them (memory(argmem: readwrite)).
; PASSES: function(staticStatePromotion),verify
; EXPECT: %x.promoted = load i32, ptr @x
; EXPECT: %y.promoted = load i32, ptr @y
; EXPECT: %x = phi i32 [ %x.promoted, %entry ], [ %x.next.sel, %latch ]
; EXPECT: %y1 = phi i32 [ %y.promoted, %entry ], [ %y, %latch ]
; EXPECT: %y = phi i32 [ %y.next, %advance ], [ %y1, %loop ]
; EXPECT: store i32 %y, ptr @y
; EXPECT: store i32 %x.next.sel, ptr @x
; EXPECT-NOT: %xv = load
; EXPECT-NOT: %yv = load
; EXPECT-NOT: store i32 %y.next, ptr @y
@x = internal global i32 0, align 4
@y = internal global i32 0, align 4

declare i32 @_ZN10ac_channelIiE20_read_bambu_internalIiEEKT_v(ptr) #0
declare void @_ZN10ac_channelIiE21_write_bambu_internalIiEEbT_(ptr, i32) #0

define void @f(ptr %in, ptr %out) {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %latch ]
  %v = call i32 @_ZN10ac_channelIiE20_read_bambu_internalIiEEKT_v(ptr %in)
  %xv = load i32, ptr @x, align 4
  %yv = load i32, ptr @y, align 4
  %xy = add i32 %xv, %yv
  %r = add i32 %v, %xy
  call void @_ZN10ac_channelIiE21_write_bambu_internalIiEEbT_(ptr %out, i32 %r)
  %x.next = add i32 %xv, 1
  %wrap = icmp eq i32 %x.next, 8
  %x.next.sel = select i1 %wrap, i32 0, i32 %x.next
  store i32 %x.next.sel, ptr @x, align 4
  br i1 %wrap, label %advance, label %latch

advance:
  %y.next = add i32 %yv, 1
  store i32 %y.next, ptr @y, align 4
  br label %latch

latch:
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 64
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

attributes #0 = { nounwind memory(argmem: readwrite) }
