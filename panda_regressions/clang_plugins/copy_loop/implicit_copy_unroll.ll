; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; The copy of a compiler-generated copy constructor that cannot be removed (both objects escape) is small: once
; inlined, its loop gets a full unroll request that replaces the unroll.disable clang gives to loops without pragma.
; PASSES: implicitCopyLoopMark,cgscc(inline),function(copyLoopForwarding),verify
; EXPECT: !"bambu.loop.implicit_copy"
; EXPECT: !"llvm.loop.unroll.full"
; EXPECT-IMPLICIT-NOT: llvm.loop.unroll.disable
%struct.pack = type { [4 x i16] }

declare zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr, ptr)
declare void @_ZN10ac_channelI4packE20_read_bambu_internalIS0_EEKT_v(ptr, ptr)
declare void @escape(ptr)
declare void @use_nocapture(ptr nocapture)
declare void @peek(ptr nocapture readonly)
declare void @clobber()

define linkonce_odr void @_ZN4packC2ERKS_(ptr %this, ptr %other) alwaysinline {
entry:
  br label %copy

copy:
  %copy.i = phi i32 [ 0, %entry ], [ %copy.n, %copy ]
  %copy.sp = getelementptr inbounds %struct.pack, ptr %other, i32 0, i32 0, i32 %copy.i
  %copy.v = load i16, ptr %copy.sp, align 2
  %copy.dp = getelementptr inbounds %struct.pack, ptr %this, i32 0, i32 0, i32 %copy.i
  store i16 %copy.v, ptr %copy.dp, align 2
  %copy.n = add nuw nsw i32 %copy.i, 1
  %copy.e = icmp eq i32 %copy.n, 4
  br i1 %copy.e, label %exit, label %copy, !llvm.loop !0

exit:
  ret void
}

define void @f(i16 %a, i16 %b, i16 %c, i16 %d) {
entry:
  %src = alloca %struct.pack, align 2
  %tmp = alloca %struct.pack, align 2
  %src0 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 0
  store i16 %a, ptr %src0, align 2
  %src1 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 1
  store i16 %b, ptr %src1, align 2
  %src2 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 2
  store i16 %c, ptr %src2, align 2
  %src3 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 3
  store i16 %d, ptr %src3, align 2
  call void @_ZN4packC2ERKS_(ptr %tmp, ptr %src)
  call void @escape(ptr %tmp)
  call void @escape(ptr %src)
  ret void
}

; What clang emits for a loop without pragma when unrolling is off.
!0 = distinct !{!0, !1}
!1 = !{!"llvm.loop.unroll.disable"}
