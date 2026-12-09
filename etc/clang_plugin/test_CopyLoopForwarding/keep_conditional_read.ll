; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; Inside a stream loop, on some iterations the channel read fills a temporary that is copied to a variable, which
; the other branch zeroes. No forwarding (the variable is also written elsewhere) and no stack move: merged with the
; temporary, the variable would be written by the read and by the other branch, and could not stay in registers.
; The copy stays (an implicit member would have it unrolled).
; PASSES: function(copyLoopForwarding),verify
; EXPECT: call void @_ZN10ac_channelI4packE20_read_bambu_internalIS0_EEKT_v(ptr sret(%struct.pack) %tmp, ptr %ch)
; EXPECT: store i16 %v, ptr %dp
%struct.pack = type { [4 x i16] }

declare void @_ZN10ac_channelI4packE20_read_bambu_internalIS0_EEKT_v(ptr, ptr)

define i16 @f(ptr %ch) {
entry:
  %x = alloca %struct.pack, align 2
  %tmp = alloca %struct.pack, align 2
  br label %outer

outer:
  %k = phi i32 [ 0, %entry ], [ %k.next, %join ]
  %acc = phi i16 [ 0, %entry ], [ %acc.next, %join ]
  %even = trunc i32 %k to i1
  br i1 %even, label %zero, label %read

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

zero:
  store i16 0, ptr %x, align 2
  %x1 = getelementptr inbounds %struct.pack, ptr %x, i32 0, i32 0, i32 1
  store i16 0, ptr %x1, align 2
  %x2 = getelementptr inbounds %struct.pack, ptr %x, i32 0, i32 0, i32 2
  store i16 0, ptr %x2, align 2
  %x3 = getelementptr inbounds %struct.pack, ptr %x, i32 0, i32 0, i32 3
  store i16 0, ptr %x3, align 2
  br label %join

join:
  %e = load i16, ptr %x, align 2
  %acc.next = add i16 %acc, %e
  %k.next = add nuw nsw i32 %k, 1
  %stop = icmp eq i32 %k.next, 8
  br i1 %stop, label %exit, label %outer

exit:
  ret i16 %acc.next
}
