; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; StaticStatePromotionPass: the statics it carries in registers across a loop.

; CASE: promote_aligned_branch
; A load on a branch of the loop claims a larger alignment than the static has. The load before the loop and the
; store on its exit always run: they take the alignment of the static (4), not the one of that load (16).
; PASSES: function(staticStatePromotion),verify
; EXPECT: %g.promoted = load i32, ptr @g, align 4
; EXPECT: store i32 %n, ptr @g, align 4
; EXPECT-IMPLICIT-NOT: align 16
@g = internal global i32 0, align 4

define i32 @f(i1 %c) nounwind {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %latch ]
  %s = phi i32 [ 0, %entry ], [ %s.next, %latch ]
  br i1 %c, label %rare, label %latch

rare:
  %r = load i32, ptr @g, align 16
  br label %latch

latch:
  %t = phi i32 [ %r, %rare ], [ 0, %loop ]
  %s.next = add i32 %s, %t
  %n = add i32 %i, 1
  store i32 %n, ptr @g, align 4
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 64
  br i1 %done, label %exit, label %loop

exit:
  ret i32 %s.next
}

; CASE: promote_branch_writeback
; Only the thread with tid 0 reads and writes the static, in a branch of the loop. The static is carried in
; registers, and its exit store runs only when an iteration stored it: a thread that never took the branch does not
; write the static, as in the original loop, and cannot overwrite the update of thread 0.
; PASSES: function(staticStatePromotion),verify
; EXPECT: %cnt.promoted = load i32, ptr @cnt
; EXPECT: %cnt.dirty = phi i1 [ false, %entry ]
; EXPECT: br i1 %cnt.dirty2, label %exit.writeback, label %exit.rest
; EXPECT: exit.writeback:
; EXPECT: store i32 %cnt, ptr @cnt
; EXPECT-IMPLICIT-NOT: %v = load
@cnt = internal global i32 0, align 4

define void @worker(i32 %tid) nounwind {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %latch ]
  %t0 = icmp eq i32 %tid, 0
  br i1 %t0, label %own, label %latch

own:
  %v = load i32, ptr @cnt, align 4
  %n = add i32 %v, 1
  store i32 %n, ptr @cnt, align 4
  br label %latch

latch:
  %i.next = add i32 %i, 1
  %d = icmp eq i32 %i.next, 8
  br i1 %d, label %exit, label %loop

exit:
  ret void
}

; CASE: promote_conditional_counters
; A stream loop keeps a position in two statics, as the hls4ml line buffers do: x is advanced on every iteration, y
; only when x wraps. Both are carried in registers across the loop, loaded once before it and stored on its exit;
; the channel read and write cannot reach them (memory(argmem: readwrite)).
; PASSES: function(staticStatePromotion),verify
; EXPECT: %x.promoted = load i32, ptr @x
; EXPECT: %y.promoted = load i32, ptr @y
; EXPECT: %y1 = phi i32 [ %y.promoted, %entry ], [ %y, %latch ]
; EXPECT: %x = phi i32 [ %x.promoted, %entry ], [ %x.next.sel, %latch ]
; EXPECT: %y = phi i32 [ %y.next, %advance ], [ %y1, %loop ]
; EXPECT: store i32 %y, ptr @y
; EXPECT: store i32 %x.next.sel, ptr @x
; EXPECT-IMPLICIT-NOT: %xv = load
; EXPECT-IMPLICIT-NOT: %yv = load
; EXPECT-IMPLICIT-NOT: store i32 %y.next, ptr @y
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

; CASE: promote_multi_exit
; The loop has two exits: an early one, taken before the static is updated, and the latch. Each exit stores the
; value the static has on its edge: the value at the start of the iteration on the early exit, the updated one on
; the latch exit. The stores of the loop go with its loads, so a store left in the output is one of the exits.
; PASSES: function(staticStatePromotion),verify
; EXPECT: %x.promoted = load i32, ptr @x
; EXPECT: store i32 %x, ptr @x
; EXPECT: store i32 %x.next, ptr @x
; EXPECT-IMPLICIT-NOT: %xv = load
@x = internal global i32 0, align 4

define i32 @f(i32 %stop) nounwind {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %body ]
  %xv = load i32, ptr @x, align 4
  %quit = icmp eq i32 %i, %stop
  br i1 %quit, label %early, label %body

body:
  %x.next = add i32 %xv, 3
  store i32 %x.next, ptr @x, align 4
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 64
  br i1 %done, label %normal, label %loop

early:
  ret i32 0

normal:
  ret i32 1
}

; CASE: promote_nosync_call
; The loop calls a function of the module that only accesses its argument and is known not to synchronize with
; another thread (nosync): the static is carried in registers across the loop.
; PASSES: function(staticStatePromotion),verify
; EXPECT: %x.promoted = load i32, ptr @x
; EXPECT: store i32 %x.next, ptr @x
; EXPECT-IMPLICIT-NOT: %xv = load
@x = internal global i32 0, align 4

define internal void @bump(ptr %p) noinline nounwind nosync memory(argmem: readwrite) {
  %v = load i32, ptr %p, align 4
  %w = add i32 %v, 1
  store i32 %w, ptr %p, align 4
  ret void
}

define void @f(ptr %c) nounwind {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  call void @bump(ptr %c)
  %xv = load i32, ptr @x, align 4
  %x.next = add i32 %xv, 1
  store i32 %x.next, ptr @x, align 4
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 64
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

; CASE: promote_odd_width
; A bank of a partitioned array of 18-bit elements: the element is wrapped in a struct, so the object takes 4 bytes
; and its accesses, as i18, only 3. The bytes past the element are never accessed: the bank is carried in registers.
; PASSES: function(staticStatePromotion),verify
; EXPECT: %w.promoted = load i18, ptr @w
; EXPECT: store i18 %n, ptr @w
; EXPECT-IMPLICIT-NOT: %a = load
%struct.fx18 = type { i18 }

@w = internal global [1 x %struct.fx18] zeroinitializer, align 4

declare i18 @_ZN10ac_channelI6ac_intILi18ELb0EEE20_read_bambu_internalIS1_EEKT_v(ptr) #0

define void @f(ptr %in) nounwind {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %v = call i18 @_ZN10ac_channelI6ac_intILi18ELb0EEE20_read_bambu_internalIS1_EEKT_v(ptr %in)
  %p = getelementptr inbounds [1 x %struct.fx18], ptr @w, i32 0, i32 0, i32 0
  %a = load i18, ptr %p, align 4
  %n = add i18 %a, %v
  store i18 %n, ptr %p, align 4
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 64
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

attributes #0 = { nounwind memory(argmem: readwrite) }

; CASE: promote_partitioned_window
; The window of a line buffer after CSROA: each cell of the partitioned static array is a bank of its own, the
; element wrapped in singleton types, accessed through zero-offset GEPs. At every iteration the window shifts
; (w0 = w1, w1 = input). Both banks are carried in registers, and so is @half, a 32-bit static accessed only as its
; first 16 bits. The stores of the loop go with its loads, so a store left in the output is the one on the exit.
; PASSES: function(staticStatePromotion),verify
; EXPECT: %w0.promoted = load i16, ptr @w0
; EXPECT: %w1.promoted = load i16, ptr @w1
; EXPECT: %half.promoted = load i16, ptr @half
; EXPECT: store i16 %s, ptr @half
; EXPECT: store i16 %v, ptr @w1
; EXPECT: store i16 %w1, ptr @w0
; EXPECT-IMPLICIT-NOT: %a = load
; EXPECT-IMPLICIT-NOT: %b = load
; EXPECT-IMPLICIT-NOT: %h = load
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

; CASE: promote_one_instance
; keep_two_instances.ll with one call site of worker, in mid, which top calls once: worker runs as one instance, the
; other end of each channel is another process, which cannot access the static, and it is carried in registers.
; PASSES: function(staticStatePromotion),verify
; EXPECT: %cnt.promoted = load i32, ptr @cnt
; EXPECT: store i32 %n, ptr @cnt
; EXPECT-IMPLICIT-NOT: %v = load
@cnt = internal global i32 0, align 4

declare i32 @_ZN10ac_channelIiE20_read_bambu_internalIiEEKT_v(ptr) #0
declare void @_ZN10ac_channelIiE21_write_bambu_internalIiEEbT_(ptr, i32) #0

define internal void @worker(ptr %tok_in, ptr %tok_out) nounwind {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %t = call i32 @_ZN10ac_channelIiE20_read_bambu_internalIiEEKT_v(ptr %tok_in)
  %v = load i32, ptr @cnt, align 4
  %n = add i32 %v, 1
  store i32 %n, ptr @cnt, align 4
  call void @_ZN10ac_channelIiE21_write_bambu_internalIiEEbT_(ptr %tok_out, i32 %n)
  %i.next = add i32 %i, 1
  %d = icmp eq i32 %i.next, 4
  br i1 %d, label %exit, label %loop

exit:
  ret void
}

define internal void @mid(ptr %a, ptr %b) nounwind {
  call void @worker(ptr %a, ptr %b)
  ret void
}

define void @top(ptr %a, ptr %b) nounwind {
  call void @mid(ptr %a, ptr %b)
  ret void
}

attributes #0 = { nounwind memory(argmem: readwrite) }

; CASE: promote_partial_module_local
; keep_partial_module_external.ll with worker local: in the module linked with other files afterwards, no other file
; can call it, its only call site is in entry, and the static is carried in registers.
; PASSES: function(staticStatePromotion),verify
; ARGS: -panda-csroa-partial-module
; EXPECT: %cnt.promoted = load i32, ptr @cnt
; EXPECT: store i32 %n, ptr @cnt
; EXPECT-IMPLICIT-NOT: %v = load
@cnt = internal global i32 0, align 4
@llvm.used = appending global [1 x ptr] [ptr @entry], section "llvm.metadata"

declare i32 @_ZN10ac_channelIiE20_read_bambu_internalIiEEKT_v(ptr) #0
declare void @_ZN10ac_channelIiE21_write_bambu_internalIiEEbT_(ptr, i32) #0

define internal void @worker(ptr %tok_in, ptr %tok_out) nounwind {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %t = call i32 @_ZN10ac_channelIiE20_read_bambu_internalIiEEKT_v(ptr %tok_in)
  %v = load i32, ptr @cnt, align 4
  %n = add i32 %v, 1
  store i32 %n, ptr @cnt, align 4
  call void @_ZN10ac_channelIiE21_write_bambu_internalIiEEbT_(ptr %tok_out, i32 %n)
  %i.next = add i32 %i, 1
  %d = icmp eq i32 %i.next, 4
  br i1 %d, label %exit, label %loop

exit:
  ret void
}

define internal void @entry(ptr %a, ptr %b) nounwind {
  call void @worker(ptr %a, ptr %b)
  ret void
}

attributes #0 = { nounwind memory(argmem: readwrite) }

; CASE: promote_partial_module_top
; A module linked with other files afterwards: worker, local, has its one call site in top, the top function (given
; to the plugin with -panda-TFN-csroa=top, as the IR cases do), which is external, as any top is: the hardware runs
; one invocation of top at a time, worker runs as one instance and the static is carried in registers.
; PASSES: function(staticStatePromotion),verify
; ARGS: -panda-csroa-partial-module
; EXPECT: %cnt.promoted = load i32, ptr @cnt
; EXPECT: store i32 %n, ptr @cnt
; EXPECT-IMPLICIT-NOT: %v = load
@cnt = internal global i32 0, align 4

declare i32 @_ZN10ac_channelIiE20_read_bambu_internalIiEEKT_v(ptr) #0
declare void @_ZN10ac_channelIiE21_write_bambu_internalIiEEbT_(ptr, i32) #0

define internal void @worker(ptr %tok_in, ptr %tok_out) nounwind {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %t = call i32 @_ZN10ac_channelIiE20_read_bambu_internalIiEEKT_v(ptr %tok_in)
  %v = load i32, ptr @cnt, align 4
  %n = add i32 %v, 1
  store i32 %n, ptr @cnt, align 4
  call void @_ZN10ac_channelIiE21_write_bambu_internalIiEEbT_(ptr %tok_out, i32 %n)
  %i.next = add i32 %i, 1
  %d = icmp eq i32 %i.next, 4
  br i1 %d, label %exit, label %loop

exit:
  ret void
}

define void @top(ptr %a, ptr %b) nounwind {
  call void @worker(ptr %a, ptr %b)
  ret void
}

attributes #0 = { nounwind memory(argmem: readwrite) }

; CASE: promote_top_called_by_main
; promote_one_instance.ll with a main that calls top twice, as a testbench in the same file would: the callers of a
; top function are not hardware, top runs one invocation at a time, and the static is carried in registers.
; PASSES: function(staticStatePromotion),verify
; EXPECT: %cnt.promoted = load i32, ptr @cnt
; EXPECT: store i32 %n, ptr @cnt
; EXPECT-IMPLICIT-NOT: %v = load
@cnt = internal global i32 0, align 4

declare i32 @_ZN10ac_channelIiE20_read_bambu_internalIiEEKT_v(ptr) #0
declare void @_ZN10ac_channelIiE21_write_bambu_internalIiEEbT_(ptr, i32) #0

define internal void @worker(ptr %tok_in, ptr %tok_out) nounwind {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %t = call i32 @_ZN10ac_channelIiE20_read_bambu_internalIiEEKT_v(ptr %tok_in)
  %v = load i32, ptr @cnt, align 4
  %n = add i32 %v, 1
  store i32 %n, ptr @cnt, align 4
  call void @_ZN10ac_channelIiE21_write_bambu_internalIiEEbT_(ptr %tok_out, i32 %n)
  %i.next = add i32 %i, 1
  %d = icmp eq i32 %i.next, 4
  br i1 %d, label %exit, label %loop

exit:
  ret void
}

define void @top(ptr %a, ptr %b) nounwind {
  call void @worker(ptr %a, ptr %b)
  ret void
}

define i32 @main() {
  call void @top(ptr null, ptr null)
  call void @top(ptr null, ptr null)
  ret i32 0
}

attributes #0 = { nounwind memory(argmem: readwrite) }

; CASE: promote_inner_when_outer_calls
; The same nest with a call that may touch the counter between the rows: the outer loop does not qualify, so the
; counter is carried across the inner loop only, and stored back at the end of every row.
; PASSES: function(staticStatePromotion),verify
; EXPECT: %cnt = phi i32 [ %cnt.promoted, %outer ]
; EXPECT-IMPLICIT-NOT: %c = load
; EXPECT-BLOCK: outer.latch store i32 %c1, ptr @cnt
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

@cnt = internal global i32 0, align 4

declare i16 @_ZN10ac_channelIsE20_read_bambu_internalIsEEKT_v(ptr) #0
declare void @_ZN10ac_channelIsE21_write_bambu_internalIsEEbT_(ptr, i16) #0
declare void @unknown()

define void @f(ptr %in, ptr %out) {
entry:
  br label %outer

outer:
  %i = phi i32 [ 0, %entry ], [ %i.next, %outer.latch ]
  br label %inner

inner:
  %j = phi i32 [ 0, %outer ], [ %j.next, %inner ]
  %v = call i16 @_ZN10ac_channelIsE20_read_bambu_internalIsEEKT_v(ptr %in)
  %v32 = zext i16 %v to i32
  %c = load i32, ptr @cnt, align 4
  %c1 = add i32 %c, %v32
  store i32 %c1, ptr @cnt, align 4
  %o = trunc i32 %c1 to i16
  call void @_ZN10ac_channelIsE21_write_bambu_internalIsEEbT_(ptr %out, i16 %o)
  %j.next = add nuw nsw i32 %j, 1
  %jd = icmp eq i32 %j.next, 8
  br i1 %jd, label %outer.latch, label %inner

outer.latch:
  call void @unknown()
  %i.next = add nuw nsw i32 %i, 1
  %id = icmp eq i32 %i.next, 8
  br i1 %id, label %exit, label %outer

exit:
  ret void
}

attributes #0 = { nounwind memory(argmem: readwrite) }

; CASE: promote_loop_nest
; A counter stored in the inner loop of a nest whose loops only call the channel seams: it is loaded before the whole
; nest and stored back after it, not at the end of every row, so nothing is stored between the two loops and the
; nest can be flattened.
; PASSES: function(staticStatePromotion),verify
; EXPECT: %cnt = phi i32 [ %cnt.promoted, %entry ]
; EXPECT-IMPLICIT-NOT: %c = load
; EXPECT-BLOCK: exit store i32 %c1, ptr @cnt
; EXPECT-NOT-BLOCK: outer.latch store
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

@cnt = internal global i32 0, align 4

declare i16 @_ZN10ac_channelIsE20_read_bambu_internalIsEEKT_v(ptr) #0
declare void @_ZN10ac_channelIsE21_write_bambu_internalIsEEbT_(ptr, i16) #0
declare void @unknown()

define void @f(ptr %in, ptr %out) {
entry:
  br label %outer

outer:
  %i = phi i32 [ 0, %entry ], [ %i.next, %outer.latch ]
  br label %inner

inner:
  %j = phi i32 [ 0, %outer ], [ %j.next, %inner ]
  %v = call i16 @_ZN10ac_channelIsE20_read_bambu_internalIsEEKT_v(ptr %in)
  %v32 = zext i16 %v to i32
  %c = load i32, ptr @cnt, align 4
  %c1 = add i32 %c, %v32
  store i32 %c1, ptr @cnt, align 4
  %o = trunc i32 %c1 to i16
  call void @_ZN10ac_channelIsE21_write_bambu_internalIsEEbT_(ptr %out, i16 %o)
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

attributes #0 = { nounwind memory(argmem: readwrite) }

; CASE: promote_nest_shapes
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

; CASE: promote_nest_inside_outer_call
; A nest of three loops whose outer loop calls an unknown function between its iterations: the middle loop is the
; largest that qualifies, so the counter, stored only on some iterations of the inner loop, is loaded before the
; middle loop and stored back after it, when it was written, in a block split from the start of the exit, which is
; still in the outer loop (LoopInfo must keep the new blocks there).
; PASSES: function(staticStatePromotion,verify<loops>),verify
; EXPECT-BLOCK: l1 %cnt.promoted = load i32, ptr @cnt
; EXPECT-BLOCK: l1.latch br i1 %cnt.dirty
; EXPECT-BLOCK: l1.latch.writeback store i32 %cnt2, ptr @cnt
; EXPECT-NOT-BLOCK: bump store
; EXPECT-BLOCK: l1.latch.rest call void @unknown()
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

@cnt = internal global i32 0, align 4

declare void @unknown()

define void @f(i32 %m) {
entry:
  br label %l1

l1:
  %i = phi i32 [ 0, %entry ], [ %i.next, %l1.latch ]
  br label %l2

l2:
  %j = phi i32 [ 0, %l1 ], [ %j.next, %l2.latch ]
  br label %l3

l3:
  %k = phi i32 [ 0, %l2 ], [ %k.next, %l3.latch ]
  %km = and i32 %k, %m
  %hit = icmp eq i32 %km, 0
  br i1 %hit, label %bump, label %l3.latch

bump:
  %c = load i32, ptr @cnt, align 4
  %c1 = add i32 %c, 1
  store i32 %c1, ptr @cnt, align 4
  br label %l3.latch

l3.latch:
  %k.next = add nuw nsw i32 %k, 1
  %kd = icmp eq i32 %k.next, 4
  br i1 %kd, label %l2.latch, label %l3

l2.latch:
  %j.next = add nuw nsw i32 %j, 1
  %jd = icmp eq i32 %j.next, 4
  br i1 %jd, label %l1.latch, label %l2

l1.latch:
  call void @unknown()
  %i.next = add nuw nsw i32 %i, 1
  %id = icmp eq i32 %i.next, 4
  br i1 %id, label %exit, label %l1

exit:
  ret void
}
