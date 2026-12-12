; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; Stack move with the source read, and read and written by a call, before the copy, and the destination read
; before the first access to the source. All the accesses to the source move to the destination, so a read of the
; source still sees what was written to it; the destination read before them sees the destination as before.
; PASSES: function(copyLoopForwarding),verify
; EXPECT: store i16 %a, ptr %x
; EXPECT: %r = load i16, ptr %x
; EXPECT: call void @update(ptr %x)
; EXPECT-NOT: %tmp = alloca
%struct.pack = type { [4 x i16] }

declare void @update(ptr nocapture)

define i16 @f(i16 %a) {
entry:
  %x = alloca %struct.pack, align 2
  %tmp = alloca %struct.pack, align 2
  %old = load i16, ptr %x, align 2
  store i16 %a, ptr %tmp, align 2
  %r = load i16, ptr %tmp, align 2
  call void @update(ptr %tmp)
  br label %copy

copy:
  %i = phi i32 [ 0, %entry ], [ %i.next, %copy ]
  %sp = getelementptr inbounds %struct.pack, ptr %tmp, i32 0, i32 0, i32 %i
  %v = load i16, ptr %sp, align 2
  %dp = getelementptr inbounds %struct.pack, ptr %x, i32 0, i32 0, i32 %i
  store i16 %v, ptr %dp, align 2
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 4
  br i1 %done, label %exit, label %copy

exit:
  %e = load i16, ptr %x, align 2
  %s0 = add i16 %old, %r
  %s1 = add i16 %s0, %e
  ret i16 %s1
}
