; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; CopyLoopForwardingPass: the copies into a temporary that it moves to the source (stack move), with typed
; pointers.

; CASE: stack_move_channel_read_typed
; stack_move_channel_read with typed pointers: the temporary written by the channel read is copied to a local variable
; and dead afterwards, and the variable is read where the read may not have happened. The read writes the variable.
; PASSES: function(copyLoopForwarding),verify
; EXPECT: call void @_ZN10ac_channelI4packE20_read_bambu_internalIS0_EEKT_v(%struct.pack* sret(%struct.pack) %x, %class.ac_channel* %ch)
; EXPECT-IMPLICIT-NOT: %tmp = alloca
%struct.pack = type { [4 x i16] }
%class.ac_channel = type { i32 }

declare void @_ZN10ac_channelI4packE20_read_bambu_internalIS0_EEKT_v(%struct.pack*, %class.ac_channel*)
declare void @llvm.lifetime.start.p0i8(i64 immarg, i8* nocapture)
declare void @llvm.lifetime.end.p0i8(i64 immarg, i8* nocapture)

define i16 @f(%class.ac_channel* %ch, i1 %c) {
entry:
  %x = alloca %struct.pack, align 2
  %tmp = alloca %struct.pack, align 2
  %tmp.i8 = bitcast %struct.pack* %tmp to i8*
  br i1 %c, label %read, label %join

read:
  call void @llvm.lifetime.start.p0i8(i64 8, i8* %tmp.i8)
  call void @_ZN10ac_channelI4packE20_read_bambu_internalIS0_EEKT_v(%struct.pack* sret(%struct.pack) %tmp, %class.ac_channel* %ch)
  br label %copy

copy:
  %i = phi i32 [ 0, %read ], [ %i.next, %copy ]
  %sp = getelementptr inbounds %struct.pack, %struct.pack* %tmp, i32 0, i32 0, i32 %i
  %v = load i16, i16* %sp, align 2
  %dp = getelementptr inbounds %struct.pack, %struct.pack* %x, i32 0, i32 0, i32 %i
  store i16 %v, i16* %dp, align 2
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 4
  br i1 %done, label %after, label %copy

after:
  call void @llvm.lifetime.end.p0i8(i64 8, i8* %tmp.i8)
  br label %join

join:
  %xp = getelementptr inbounds %struct.pack, %struct.pack* %x, i32 0, i32 0, i32 0
  %e = load i16, i16* %xp, align 2
  ret i16 %e
}
