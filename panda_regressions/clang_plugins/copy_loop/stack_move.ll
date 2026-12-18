; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; CopyLoopForwardingPass: the copies into a temporary that it moves to the source (stack move).

; CASE: stack_move_accesses_before_copy
; Stack move with the source read, and read and written by a call, before the copy, and the destination read
; before the first access to the source. All the accesses to the source move to the destination, so a read of the
; source still sees what was written to it; the destination read before them sees the destination as before.
; PASSES: function(copyLoopForwarding),verify
; EXPECT: store i16 %a, ptr %x
; EXPECT: %r = load i16, ptr %x
; EXPECT: call void @update(ptr %x)
; EXPECT-IMPLICIT-NOT: %tmp = alloca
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

; CASE: stack_move_channel_read
; Stack move: the temporary written by the channel read is copied to a local variable and dead afterwards. The
; variable is read where the read may not have happened (no forwarding), so the read writes the variable directly.
; PASSES: function(copyLoopForwarding),verify
; EXPECT: call void @_ZN10ac_channelI4packE20_read_bambu_internalIS0_EEKT_v(ptr sret(%struct.pack) %x, ptr %ch)
; EXPECT-IMPLICIT-NOT: %tmp = alloca
%struct.pack = type { [4 x i16] }

declare void @_ZN10ac_channelI4packE20_read_bambu_internalIS0_EEKT_v(ptr, ptr)

define i16 @f(ptr %ch, i1 %c) {
entry:
  %x = alloca %struct.pack, align 2
  %tmp = alloca %struct.pack, align 2
  br i1 %c, label %read, label %join

read:
  call void @_ZN10ac_channelI4packE20_read_bambu_internalIS0_EEKT_v(ptr sret(%struct.pack) %tmp, ptr %ch)
  br label %copy

copy:
  %i = phi i32 [ 0, %read ], [ %i.next, %copy ]
  %sp = getelementptr inbounds %struct.pack, ptr %tmp, i32 0, i32 0, i32 %i
  %v = load i16, ptr %sp, align 2
  %dp = getelementptr inbounds %struct.pack, ptr %x, i32 0, i32 0, i32 %i
  store i16 %v, ptr %dp, align 2
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 4
  br i1 %done, label %join, label %copy

join:
  %e = load i16, ptr %x, align 2
  ret i16 %e
}
