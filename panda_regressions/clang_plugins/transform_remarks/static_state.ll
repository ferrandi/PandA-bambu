; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; Remarks of StaticStatePromotionPass (-panda-transform-remarks): why a static written in a loop stays in memory. The
; output IR is the one of the same case without remarks, in static_state/keep.ll.

; CASE: remark_off_by_default
; Without -panda-transform-remarks nothing is printed.
; PASSES: function(staticStatePromotion),verify
; EXPECT: %own.promoted = load i32, ptr @own
; EXPECT: store i32 %x.next, ptr @x
; EXPECT-STDERR-NOT: remark:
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

; CASE: remark_shared_static
; @x is also read by @g: the remark says so, at the store, located with the debug information of the module. @own is
; promoted: no remark.
; PASSES: function(staticStatePromotion),verify
; ARGS: -panda-transform-remarks
; EXPECT: %own.promoted = load i32, ptr @own
; EXPECT: store i32 %x.next, ptr @x
; EXPECT-STDERR: acc.c:7:5: remark: static-state-promotion: in function 'f': static 'x' is written in a loop and stays in memory: it is also accessed in function 'g'
; EXPECT-STDERR-IMPLICIT-NOT: 'own'
@x = internal global i32 0, align 4
@own = internal global i32 0, align 4

define void @f() !dbg !5 {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %xv = load i32, ptr @x, align 4, !dbg !9
  %x.next = add i32 %xv, 1, !dbg !9
  store i32 %x.next, ptr @x, align 4, !dbg !9
  %ov = load i32, ptr @own, align 4, !dbg !10
  %o.next = add i32 %ov, 3, !dbg !10
  store i32 %o.next, ptr @own, align 4, !dbg !10
  %i.next = add nuw nsw i32 %i, 1, !dbg !8
  %done = icmp eq i32 %i.next, 64, !dbg !8
  br i1 %done, label %exit, label %loop, !dbg !8

exit:
  ret void, !dbg !11
}

define i32 @g() {
  %v = load i32, ptr @x, align 4
  ret i32 %v
}

!llvm.dbg.cu = !{!0}
!llvm.module.flags = !{!3, !4}

!0 = distinct !DICompileUnit(language: DW_LANG_C99, file: !1, producer: "clang", isOptimized: true, runtimeVersion: 0, emissionKind: LineTablesOnly)
!1 = !DIFile(filename: "acc.c", directory: "/src")
!3 = !{i32 2, !"Debug Info Version", i32 3}
!4 = !{i32 7, !"Dwarf Version", i32 5}
!5 = distinct !DISubprogram(name: "f", scope: !1, file: !1, line: 3, type: !6, scopeLine: 3, spFlags: DISPFlagDefinition | DISPFlagOptimized, unit: !0)
!6 = !DISubroutineType(types: !7)
!7 = !{}
!8 = !DILocation(line: 5, column: 3, scope: !5)
!9 = !DILocation(line: 7, column: 5, scope: !5)
!10 = !DILocation(line: 8, column: 5, scope: !5)
!11 = !DILocation(line: 10, column: 1, scope: !5)

; CASE: remark_address_taken
; The address of the static goes to a call: it stays in memory, and the remark names the call. Without debug
; information the function names the place.
; PASSES: function(staticStatePromotion),verify
; ARGS: -panda-transform-remarks
; EXPECT: store i32 %x.next, ptr @x
; EXPECT-IMPLICIT-NOT: x.promoted
; EXPECT-STDERR: remark: static-state-promotion: in function 'f': static 'x' is written in a loop and stays in memory: it is passed to 'touch'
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

; CASE: remark_array_static
; A static array indexed in the loop: only a static accessed as one scalar is carried in a register. The C++ name of
; the static is shown demangled.
; PASSES: function(staticStatePromotion),verify
; ARGS: -panda-transform-remarks
; EXPECT: store i32 %n, ptr %p
; EXPECT-STDERR: remark: static-state-promotion: in function 'f()': static 'f()::buf' is written in a loop and stays in memory: it is accessed at an offset, as an element of an array or a field of a record
; EXPECT-STDERR: partitioning it completely (#pragma HLS array_partition complete) makes each element a scalar
@_ZZ1fvE3buf = internal global [4 x i32] zeroinitializer, align 4

define void @_Z1fv() {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %k = and i32 %i, 3
  %p = getelementptr inbounds [4 x i32], ptr @_ZZ1fvE3buf, i32 0, i32 %k
  %v = load i32, ptr %p, align 4
  %n = add i32 %v, 1
  store i32 %n, ptr %p, align 4
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 64
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

; CASE: remark_lock_call
; The loop calls functions of the module that take a lock with atomics: they may synchronize with another thread.
; PASSES: function(staticStatePromotion),verify
; ARGS: -panda-transform-remarks
; EXPECT: store i32 %n, ptr @cnt
; EXPECT-IMPLICIT-NOT: cnt.promoted
; EXPECT-STDERR: remark: static-state-promotion: in function 'worker': static 'cnt' stays in memory across the loop that writes it, at depth 1: the loop calls 'lock', which is not known to never synchronize with another thread (nosync)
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

; CASE: remark_may_throw_call
; The loop calls a function that may unwind past the write-back on the exits.
; PASSES: function(staticStatePromotion),verify
; ARGS: -panda-transform-remarks
; EXPECT: store i32 %x.next, ptr @x
; EXPECT-STDERR: in function 'f': static 'x' stays in memory across the loop that writes it, at depth 1: the loop calls '
; EXPECT-STDERR: ', which may throw an exception and leave the loop without storing the static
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

; CASE: remark_unknown_call
; The loop calls a function that may access any memory, the static included.
; PASSES: function(staticStatePromotion),verify
; ARGS: -panda-transform-remarks
; EXPECT: store i32 %x.next, ptr @x
; EXPECT-STDERR: the loop calls 'g', which may access the static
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

; CASE: remark_two_instances
; worker is called twice: the two calls may be two processes of a dataflow region ordered by the channel, so the
; channel accesses may synchronize and the static stays in memory.
; PASSES: function(staticStatePromotion),verify
; ARGS: -panda-transform-remarks
; EXPECT: store i32 %n, ptr @cnt
; EXPECT-IMPLICIT-NOT: cnt.promoted
; EXPECT-STDERR: remark: static-state-promotion: in function 'worker': static 'cnt' stays in memory across the loop that writes it, at depth 1: the loop accesses a channel ('
; EXPECT-STDERR: and the function may run as more than one instance, which may synchronize through the channel: it or a function that calls it has several call sites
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
