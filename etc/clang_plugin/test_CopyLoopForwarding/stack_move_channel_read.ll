; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; Stack move: the temporary written by the channel read is copied to a local variable and dead afterwards. The
; variable is read where the read may not have happened (no forwarding), so the read writes the variable directly.
; PASSES: function(copyLoopForwarding),verify
; EXPECT: call void @_ZN10ac_channelI4packE20_read_bambu_internalIS0_EEKT_v(ptr sret(%struct.pack) %x, ptr %ch)
; EXPECT-NOT: %tmp = alloca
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
