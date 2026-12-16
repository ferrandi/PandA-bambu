; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; No stack move: the call that writes the source also reads the destination (here the channel argument). Merged, the
; call would read and write the same object.
; PASSES: function(copyLoopForwarding),verify
; EXPECT: %tmp = alloca
; EXPECT: call void @_ZN10ac_channelI4packE20_read_bambu_internalIS0_EEKT_v(ptr sret(%struct.pack) %tmp, ptr nocapture readonly %x)
%struct.pack = type { [4 x i16] }

declare void @_ZN10ac_channelI4packE20_read_bambu_internalIS0_EEKT_v(ptr, ptr)

define i16 @f() {
entry:
  %x = alloca %struct.pack, align 2
  %tmp = alloca %struct.pack, align 2
  call void @_ZN10ac_channelI4packE20_read_bambu_internalIS0_EEKT_v(ptr sret(%struct.pack) %tmp, ptr nocapture readonly %x)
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
  ret i16 %e
}
