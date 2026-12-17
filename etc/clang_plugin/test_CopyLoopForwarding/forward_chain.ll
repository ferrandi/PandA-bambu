; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; Chain: src -> t1 -> t2 -> channel write. Both copies disappear and the write takes src.
; PASSES: function(copyLoopForwarding),verify
; EXPECT: call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %src)
; EXPECT-NOT: %t1 = alloca
; EXPECT-NOT: %t2 = alloca
%struct.pack = type { [4 x i16] }

declare zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr, ptr)
declare void @_ZN10ac_channelI4packE20_read_bambu_internalIS0_EEKT_v(ptr, ptr)
declare void @escape(ptr)
declare void @use_nocapture(ptr nocapture)
declare void @peek(ptr nocapture readonly)
declare void @clobber()

define void @f(ptr %ch, i16 %a, i16 %b, i16 %c, i16 %d) {
entry:
  %src = alloca %struct.pack, align 2
  %t1 = alloca %struct.pack, align 2
  %t2 = alloca %struct.pack, align 2
  %src0 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 0
  store i16 %a, ptr %src0, align 2
  %src1 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 1
  store i16 %b, ptr %src1, align 2
  %src2 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 2
  store i16 %c, ptr %src2, align 2
  %src3 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 3
  store i16 %d, ptr %src3, align 2
  br label %c1

c1:
  %c1.i = phi i32 [ 0, %entry ], [ %c1.n, %c1 ]
  %c1.sp = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 %c1.i
  %c1.v = load i16, ptr %c1.sp, align 2
  %c1.dp = getelementptr inbounds %struct.pack, ptr %t1, i32 0, i32 0, i32 %c1.i
  store i16 %c1.v, ptr %c1.dp, align 2
  %c1.n = add nuw nsw i32 %c1.i, 1
  %c1.e = icmp eq i32 %c1.n, 4
  br i1 %c1.e, label %mid, label %c1

mid:
  br label %c2

c2:
  %c2.i = phi i32 [ 0, %mid ], [ %c2.n, %c2 ]
  %c2.sp = getelementptr inbounds %struct.pack, ptr %t1, i32 0, i32 0, i32 %c2.i
  %c2.v = load i16, ptr %c2.sp, align 2
  %c2.dp = getelementptr inbounds %struct.pack, ptr %t2, i32 0, i32 0, i32 %c2.i
  store i16 %c2.v, ptr %c2.dp, align 2
  %c2.n = add nuw nsw i32 %c2.i, 1
  %c2.e = icmp eq i32 %c2.n, 4
  br i1 %c2.e, label %exit, label %c2

exit:
  %r = call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %t2)
  ret void
}
