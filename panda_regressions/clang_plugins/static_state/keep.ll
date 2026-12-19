; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; StaticStatePromotionPass: the statics it must leave in memory.

; CASE: keep_address_taken
; The address of the static is passed to a call before the loop: another pointer may reach it, so it stays in
; memory, although the loop itself has no call.
; PASSES: function(staticStatePromotion),verify
; EXPECT: store i32 %x.next, ptr @x
; EXPECT-IMPLICIT-NOT: x.promoted
@x = internal global i32 0, align 4

declare void @touch(ptr) #0

define void @f() {
entry:
  call void @touch(ptr @x)
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %xv = load i32, ptr @x, align 4
  %x.next = add i32 %xv, 1
  store i32 %x.next, ptr @x, align 4
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 64
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

attributes #0 = { nounwind memory(argmem: readwrite) }

; CASE: keep_atomic_lock
; Only the thread with tid 0 updates the static, under a lock taken with atomics. Promoting it would move the load
; before the loop and the store after it, outside the lock, and the other threads would store back a value they
; never wrote: the static stays in memory.
; PASSES: function(staticStatePromotion),verify
; EXPECT: %v = load i32, ptr @cnt
; EXPECT: store i32 %n, ptr @cnt
; EXPECT-IMPLICIT-NOT: cnt.promoted
@cnt = internal global i32 0, align 4
@lock = global i32 0, align 4

define void @worker(i32 %tid) nounwind {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %latch ]
  %t0 = icmp eq i32 %tid, 0
  br i1 %t0, label %own, label %latch

own:
  %o = atomicrmw xchg ptr @lock, i32 1 acquire
  %v = load i32, ptr @cnt, align 4
  %n = add i32 %v, 1
  store i32 %n, ptr @cnt, align 4
  store atomic i32 0, ptr @lock release, align 4
  br label %latch

latch:
  %i.next = add i32 %i, 1
  %d = icmp eq i32 %i.next, 8
  br i1 %d, label %exit, label %loop

exit:
  ret void
}

; CASE: keep_external_lock
; keep_lock_call.ll with the lock defined in another compilation unit: the declarations only touch their argument
; (memory(argmem: readwrite)) and do not unwind, but they are not nosync. The static stays in memory, inside the lock.
; PASSES: function(staticStatePromotion),verify
; EXPECT: %v = load i32, ptr @cnt
; EXPECT: store i32 %n, ptr @cnt
; EXPECT-IMPLICIT-NOT: cnt.promoted
@cnt = internal global i32 0, align 4

declare void @lock(ptr) nounwind memory(argmem: readwrite)
declare void @unlock(ptr) nounwind memory(argmem: readwrite)

define void @worker(i32 %tid, ptr %lk) nounwind {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %latch ]
  %t0 = icmp eq i32 %tid, 0
  br i1 %t0, label %own, label %latch

own:
  call void @lock(ptr %lk)
  %v = load i32, ptr @cnt, align 4
  %n = add i32 %v, 1
  store i32 %n, ptr @cnt, align 4
  call void @unlock(ptr %lk)
  br label %latch

latch:
  %i.next = add i32 %i, 1
  %d = icmp eq i32 %i.next, 8
  br i1 %d, label %exit, label %loop

exit:
  ret void
}

; CASE: keep_fence
; A fence orders the update of the static with the accesses of another thread: the static stays in memory.
; PASSES: function(staticStatePromotion),verify
; EXPECT: %v = load i32, ptr @cnt
; EXPECT: store i32 %n, ptr @cnt
; EXPECT-IMPLICIT-NOT: cnt.promoted
@cnt = internal global i32 0, align 4

define void @f() nounwind {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %v = load i32, ptr @cnt, align 4
  %n = add i32 %v, 1
  store i32 %n, ptr @cnt, align 4
  fence seq_cst
  %i.next = add i32 %i, 1
  %d = icmp eq i32 %i.next, 8
  br i1 %d, label %exit, label %loop

exit:
  ret void
}

; CASE: keep_lock_call
; keep_atomic_lock.ll with the lock taken in functions of the module: their atomics only touch their argument, so
; they are memory(argmem: readwrite), as function-attrs infers, but they synchronize with the other threads. They are
; not nosync: the static stays in memory, inside the lock.
; PASSES: function(staticStatePromotion),verify
; EXPECT: %v = load i32, ptr @cnt
; EXPECT: store i32 %n, ptr @cnt
; EXPECT-IMPLICIT-NOT: cnt.promoted
@cnt = internal global i32 0, align 4

define internal void @lock(ptr %l) noinline nounwind memory(argmem: readwrite) {
entry:
  br label %spin

spin:
  %o = atomicrmw xchg ptr %l, i32 1 acquire
  %b = icmp ne i32 %o, 0
  br i1 %b, label %spin, label %done

done:
  ret void
}

define internal void @unlock(ptr %l) noinline nounwind memory(argmem: readwrite) {
  store atomic i32 0, ptr %l release, align 4
  ret void
}

define void @worker(i32 %tid, ptr %lk) nounwind {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %latch ]
  %t0 = icmp eq i32 %tid, 0
  br i1 %t0, label %own, label %latch

own:
  call void @lock(ptr %lk)
  %v = load i32, ptr @cnt, align 4
  %n = add i32 %v, 1
  store i32 %n, ptr @cnt, align 4
  call void @unlock(ptr %lk)
  br label %latch

latch:
  %i.next = add i32 %i, 1
  %d = icmp eq i32 %i.next, 8
  br i1 %d, label %exit, label %loop

exit:
  ret void
}

; CASE: keep_may_throw_call
; The loop calls a channel read that only accesses its argument but may unwind: the loop could be left through the
; unwinding, past the write-back on its exits, so the static stays in memory.
; PASSES: function(staticStatePromotion),verify
; EXPECT: store i32 %x.next, ptr @x
; EXPECT-IMPLICIT-NOT: x.promoted
@x = internal global i32 0, align 4

declare i32 @_ZN10ac_channelIiE20_read_bambu_internalIiEEKT_v(ptr) memory(argmem: readwrite)

define void @f(ptr %in) nounwind {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %v = call i32 @_ZN10ac_channelIiE20_read_bambu_internalIiEEKT_v(ptr %in)
  %xv = load i32, ptr @x, align 4
  %x.next = add i32 %xv, %v
  store i32 %x.next, ptr @x, align 4
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 64
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

; CASE: keep_mixed_types
; The static is read as i16 and written as i32: the accesses do not agree on its value, so it stays in memory.
; PASSES: function(staticStatePromotion),verify
; EXPECT: %h = load i16, ptr @s
; EXPECT: store i32 %w, ptr @s
; EXPECT-IMPLICIT-NOT: s.promoted
@s = internal global i32 0, align 4

define void @f() nounwind {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %h = load i16, ptr @s, align 4
  %e = zext i16 %h to i32
  %w = add i32 %e, 1
  store i32 %w, ptr @s, align 4
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 64
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

; CASE: keep_shared_static
; The static is also accessed by another function, which may run at the same time (a dataflow process): it stays in
; memory. The static only accessed by @f is promoted.
; PASSES: function(staticStatePromotion),verify
; EXPECT: %own.promoted = load i32, ptr @own
; EXPECT-IMPLICIT-NOT: x.promoted
; EXPECT: store i32 %x.next, ptr @x
@x = internal global i32 0, align 4
@own = internal global i32 0, align 4

define void @f() {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %xv = load i32, ptr @x, align 4
  %x.next = add i32 %xv, 1
  store i32 %x.next, ptr @x, align 4
  %ov = load i32, ptr @own, align 4
  %o.next = add i32 %ov, 3
  store i32 %o.next, ptr @own, align 4
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 64
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

define i32 @g() {
  %v = load i32, ptr @x, align 4
  ret i32 %v
}

; CASE: keep_unknown_call
; The loop calls a function that does not unwind nor synchronize but may access any memory, and could reach the
; static through a callback into the module: the static stays in memory.
; PASSES: function(staticStatePromotion),verify
; EXPECT: store i32 %x.next, ptr @x
; EXPECT-IMPLICIT-NOT: x.promoted
@x = internal global i32 0, align 4

declare void @g(i32) nounwind nosync

define void @f() {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %xv = load i32, ptr @x, align 4
  call void @g(i32 %xv)
  %x.next = add i32 %xv, 1
  store i32 %x.next, ptr @x, align 4
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 64
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

; CASE: keep_volatile_external
; A volatile static and an external global keep their memory accesses.
; PASSES: function(staticStatePromotion),verify
; EXPECT: store volatile i32 %x.next, ptr @x
; EXPECT: store i32 %e.next, ptr @e
; EXPECT-IMPLICIT-NOT: .promoted
@x = internal global i32 0, align 4
@e = global i32 0, align 4

define void @f() {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %xv = load volatile i32, ptr @x, align 4
  %x.next = add i32 %xv, 1
  store volatile i32 %x.next, ptr @x, align 4
  %ev = load i32, ptr @e, align 4
  %e.next = add i32 %ev, 1
  store i32 %e.next, ptr @e, align 4
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 64
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

; CASE: keep_wider_access
; The static takes 2 bytes and is accessed as i32: the load moved before the loop would read past the object, so it
; stays in memory.
; PASSES: function(staticStatePromotion),verify
; EXPECT: %xv = load i32, ptr @x
; EXPECT: store i32 %x.next, ptr @x
; EXPECT-IMPLICIT-NOT: x.promoted
@x = internal global i16 0, align 4

define void @f() nounwind {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %xv = load i32, ptr @x, align 4
  %x.next = add i32 %xv, 1
  store i32 %x.next, ptr @x, align 4
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 64
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

; CASE: keep_two_instances
; worker waits for a token on a channel before it increments a static counter, and passes the token on. top calls it
; twice: the two calls may be two processes of a dataflow region, running at the same time on the same static and
; ordered by the token. Promoting the static would load it in both before the wait, and one increment would be lost:
; with two call sites the channel seams may synchronize, and the static stays in memory.
; PASSES: function(staticStatePromotion),verify
; EXPECT: %v = load i32, ptr @cnt
; EXPECT: store i32 %n, ptr @cnt
; EXPECT-IMPLICIT-NOT: cnt.promoted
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

define void @top(ptr %a, ptr %b, ptr %c) nounwind {
  call void @worker(ptr %a, ptr %b)
  call void @worker(ptr %b, ptr %c)
  ret void
}

attributes #0 = { nounwind memory(argmem: readwrite) }

; CASE: keep_caller_two_instances
; keep_two_instances.ll with one call site of worker, in mid, which top calls twice: two instances of mid, so of
; worker, may run at the same time, and the static stays in memory.
; PASSES: function(staticStatePromotion),verify
; EXPECT: %v = load i32, ptr @cnt
; EXPECT: store i32 %n, ptr @cnt
; EXPECT-IMPLICIT-NOT: cnt.promoted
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

define void @top(ptr %a, ptr %b, ptr %c) nounwind {
  call void @mid(ptr %a, ptr %b)
  call void @mid(ptr %b, ptr %c)
  ret void
}

attributes #0 = { nounwind memory(argmem: readwrite) }

; CASE: keep_function_pointer
; keep_two_instances.ll with one call of worker, but its address stored in a global: worker may also run, through the
; pointer, on another thread, and the static stays in memory.
; PASSES: function(staticStatePromotion),verify
; EXPECT: %v = load i32, ptr @cnt
; EXPECT: store i32 %n, ptr @cnt
; EXPECT-IMPLICIT-NOT: cnt.promoted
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

@fp = global ptr @worker

define void @top(ptr %a, ptr %b) nounwind {
  call void @worker(ptr %a, ptr %b)
  ret void
}

attributes #0 = { nounwind memory(argmem: readwrite) }

; CASE: keep_partial_module_external
; A module linked with other files afterwards (-panda-csroa-partial-module). worker has one call site here, in entry,
; a local function listed only in llvm.used, but worker is not local: another file may call it, maybe from two
; processes ordered by the token, and the static stays in memory.
; PASSES: function(staticStatePromotion),verify
; ARGS: -panda-csroa-partial-module
; EXPECT: %v = load i32, ptr @cnt
; EXPECT: store i32 %n, ptr @cnt
; EXPECT-IMPLICIT-NOT: cnt.promoted
@cnt = internal global i32 0, align 4
@llvm.used = appending global [1 x ptr] [ptr @entry], section "llvm.metadata"

declare i32 @_ZN10ac_channelIiE20_read_bambu_internalIiEEKT_v(ptr) #0
declare void @_ZN10ac_channelIiE21_write_bambu_internalIiEEbT_(ptr, i32) #0

define void @worker(ptr %tok_in, ptr %tok_out) nounwind {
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

; CASE: keep_nest_inner_atomic
; A static updated in the body of the outer loop of a nest whose inner loop takes part in a protocol with atomics:
; the nest is the region of the promotion, so what its inner loops do counts, and the static stays in memory.
; PASSES: function(staticStatePromotion),verify
; EXPECT: store i32 %b, ptr @s
; EXPECT-IMPLICIT-NOT: s.promoted
@s = internal global i32 0, align 4
@lock = global i32 0, align 4

define void @f(ptr %p, i32 %n) {
entry:
  br label %outer

outer:
  %i = phi i32 [ 0, %entry ], [ %i.next, %latch ]
  %a = load i32, ptr @s, align 4
  %b = add i32 %a, 1
  store i32 %b, ptr @s, align 4
  br label %inner

inner:
  %j = phi i32 [ 0, %outer ], [ %j.next, %inner ]
  %r = atomicrmw add ptr @lock, i32 1 seq_cst
  %j.next = add i32 %j, 1
  %jd = icmp eq i32 %j.next, 4
  br i1 %jd, label %latch, label %inner

latch:
  %i.next = add i32 %i, 1
  %id = icmp eq i32 %i.next, %n
  br i1 %id, label %exit, label %outer

exit:
  ret void
}

; CASE: keep_nest_inner_sync_call
; keep_nest_inner_atomic with a call in the inner loop that only accesses its argument but may synchronize with
; another thread (no nosync): the static stays in memory.
; PASSES: function(staticStatePromotion),verify
; EXPECT: store i32 %b, ptr @s2
; EXPECT-IMPLICIT-NOT: s2.promoted
@s2 = internal global i32 0, align 4
@lock = global i32 0, align 4
declare void @argsync(ptr) #0

define void @f(ptr %p, i32 %n) {
entry:
  br label %outer

outer:
  %i = phi i32 [ 0, %entry ], [ %i.next, %latch ]
  %a = load i32, ptr @s2, align 4
  %b = add i32 %a, 1
  store i32 %b, ptr @s2, align 4
  br label %inner

inner:
  %j = phi i32 [ 0, %outer ], [ %j.next, %inner ]
  call void @argsync(ptr %p)
  %j.next = add i32 %j, 1
  %jd = icmp eq i32 %j.next, 4
  br i1 %jd, label %latch, label %inner

latch:
  %i.next = add i32 %i, 1
  %id = icmp eq i32 %i.next, %n
  br i1 %id, label %exit, label %outer

exit:
  ret void
}

attributes #0 = { nounwind memory(argmem: readwrite) }
