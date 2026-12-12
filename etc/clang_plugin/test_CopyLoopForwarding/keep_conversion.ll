; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; Not a copy: the elements are widened on the way (sign extension).
; PASSES: function(copyLoopForwarding),verify
; EXPECT: store i32 %copy.w
; EXPECT: %tmp = alloca
%struct.pack = type { [4 x i16] }

declare zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr, ptr)
declare void @_ZN10ac_channelI4packE20_read_bambu_internalIS0_EEKT_v(ptr, ptr)
declare void @escape(ptr)
declare void @use_nocapture(ptr nocapture)
declare void @peek(ptr nocapture readonly)
declare void @clobber()

define i32 @f(i16 %a, i16 %b, i16 %c, i16 %d) {
entry:
  %src = alloca %struct.pack, align 2
  %tmp = alloca [4 x i32], align 4
  %src0 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 0
  store i16 %a, ptr %src0, align 2
  %src1 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 1
  store i16 %b, ptr %src1, align 2
  %src2 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 2
  store i16 %c, ptr %src2, align 2
  %src3 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 3
  store i16 %d, ptr %src3, align 2
  br label %copy

copy:
  %copy.i = phi i32 [ 0, %entry ], [ %copy.n, %copy ]
  %copy.sp = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 %copy.i
  %copy.v = load i16, ptr %copy.sp, align 2
  %copy.w = sext i16 %copy.v to i32
  %copy.dp = getelementptr inbounds [4 x i32], ptr %tmp, i32 0, i32 %copy.i
  store i32 %copy.w, ptr %copy.dp, align 4
  %copy.n = add nuw nsw i32 %copy.i, 1
  %copy.e = icmp eq i32 %copy.n, 4
  br i1 %copy.e, label %exit, label %copy

exit:
  call void @peek(ptr %tmp)
  %x = load i32, ptr %tmp, align 4
  ret i32 %x
}
