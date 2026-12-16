; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; 20 independent copies src<k> -> t<k> -> channel write, more than the rounds of the pass, and a chain
; s -> u1 -> u2 -> channel write in the same function: one round rewrites every independent copy, the chain
; takes a round per link. No temporary is left, and every write takes its source.
; PASSES: function(copyLoopForwarding),verify
; EXPECT: call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %src0)
; EXPECT: call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %src1)
; EXPECT: call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %src2)
; EXPECT: call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %src3)
; EXPECT: call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %src4)
; EXPECT: call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %src5)
; EXPECT: call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %src6)
; EXPECT: call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %src7)
; EXPECT: call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %src8)
; EXPECT: call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %src9)
; EXPECT: call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %src10)
; EXPECT: call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %src11)
; EXPECT: call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %src12)
; EXPECT: call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %src13)
; EXPECT: call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %src14)
; EXPECT: call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %src15)
; EXPECT: call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %src16)
; EXPECT: call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %src17)
; EXPECT: call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %src18)
; EXPECT: call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %src19)
; EXPECT: call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %s)
; EXPECT-NOT: %t0 = alloca
; EXPECT-NOT: %t1 = alloca
; EXPECT-NOT: %t2 = alloca
; EXPECT-NOT: %t3 = alloca
; EXPECT-NOT: %t4 = alloca
; EXPECT-NOT: %t5 = alloca
; EXPECT-NOT: %t6 = alloca
; EXPECT-NOT: %t7 = alloca
; EXPECT-NOT: %t8 = alloca
; EXPECT-NOT: %t9 = alloca
; EXPECT-NOT: %t10 = alloca
; EXPECT-NOT: %t11 = alloca
; EXPECT-NOT: %t12 = alloca
; EXPECT-NOT: %t13 = alloca
; EXPECT-NOT: %t14 = alloca
; EXPECT-NOT: %t15 = alloca
; EXPECT-NOT: %t16 = alloca
; EXPECT-NOT: %t17 = alloca
; EXPECT-NOT: %t18 = alloca
; EXPECT-NOT: %t19 = alloca
; EXPECT-NOT: %u1 = alloca
; EXPECT-NOT: %u2 = alloca
%struct.pack = type { [4 x i16] }

declare zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr, ptr)

define void @f(ptr %ch, i16 %a, i16 %b, i16 %c, i16 %d) {
entry:
  %src0 = alloca %struct.pack, align 2
  %src1 = alloca %struct.pack, align 2
  %src2 = alloca %struct.pack, align 2
  %src3 = alloca %struct.pack, align 2
  %src4 = alloca %struct.pack, align 2
  %src5 = alloca %struct.pack, align 2
  %src6 = alloca %struct.pack, align 2
  %src7 = alloca %struct.pack, align 2
  %src8 = alloca %struct.pack, align 2
  %src9 = alloca %struct.pack, align 2
  %src10 = alloca %struct.pack, align 2
  %src11 = alloca %struct.pack, align 2
  %src12 = alloca %struct.pack, align 2
  %src13 = alloca %struct.pack, align 2
  %src14 = alloca %struct.pack, align 2
  %src15 = alloca %struct.pack, align 2
  %src16 = alloca %struct.pack, align 2
  %src17 = alloca %struct.pack, align 2
  %src18 = alloca %struct.pack, align 2
  %src19 = alloca %struct.pack, align 2
  %t0 = alloca %struct.pack, align 2
  %t1 = alloca %struct.pack, align 2
  %t2 = alloca %struct.pack, align 2
  %t3 = alloca %struct.pack, align 2
  %t4 = alloca %struct.pack, align 2
  %t5 = alloca %struct.pack, align 2
  %t6 = alloca %struct.pack, align 2
  %t7 = alloca %struct.pack, align 2
  %t8 = alloca %struct.pack, align 2
  %t9 = alloca %struct.pack, align 2
  %t10 = alloca %struct.pack, align 2
  %t11 = alloca %struct.pack, align 2
  %t12 = alloca %struct.pack, align 2
  %t13 = alloca %struct.pack, align 2
  %t14 = alloca %struct.pack, align 2
  %t15 = alloca %struct.pack, align 2
  %t16 = alloca %struct.pack, align 2
  %t17 = alloca %struct.pack, align 2
  %t18 = alloca %struct.pack, align 2
  %t19 = alloca %struct.pack, align 2
  %s = alloca %struct.pack, align 2
  %u1 = alloca %struct.pack, align 2
  %u2 = alloca %struct.pack, align 2
  %src0.0 = getelementptr inbounds %struct.pack, ptr %src0, i32 0, i32 0, i32 0
  store i16 %a, ptr %src0.0, align 2
  %src0.1 = getelementptr inbounds %struct.pack, ptr %src0, i32 0, i32 0, i32 1
  store i16 %b, ptr %src0.1, align 2
  %src0.2 = getelementptr inbounds %struct.pack, ptr %src0, i32 0, i32 0, i32 2
  store i16 %c, ptr %src0.2, align 2
  %src0.3 = getelementptr inbounds %struct.pack, ptr %src0, i32 0, i32 0, i32 3
  store i16 %d, ptr %src0.3, align 2
  %src1.0 = getelementptr inbounds %struct.pack, ptr %src1, i32 0, i32 0, i32 0
  store i16 %a, ptr %src1.0, align 2
  %src1.1 = getelementptr inbounds %struct.pack, ptr %src1, i32 0, i32 0, i32 1
  store i16 %b, ptr %src1.1, align 2
  %src1.2 = getelementptr inbounds %struct.pack, ptr %src1, i32 0, i32 0, i32 2
  store i16 %c, ptr %src1.2, align 2
  %src1.3 = getelementptr inbounds %struct.pack, ptr %src1, i32 0, i32 0, i32 3
  store i16 %d, ptr %src1.3, align 2
  %src2.0 = getelementptr inbounds %struct.pack, ptr %src2, i32 0, i32 0, i32 0
  store i16 %a, ptr %src2.0, align 2
  %src2.1 = getelementptr inbounds %struct.pack, ptr %src2, i32 0, i32 0, i32 1
  store i16 %b, ptr %src2.1, align 2
  %src2.2 = getelementptr inbounds %struct.pack, ptr %src2, i32 0, i32 0, i32 2
  store i16 %c, ptr %src2.2, align 2
  %src2.3 = getelementptr inbounds %struct.pack, ptr %src2, i32 0, i32 0, i32 3
  store i16 %d, ptr %src2.3, align 2
  %src3.0 = getelementptr inbounds %struct.pack, ptr %src3, i32 0, i32 0, i32 0
  store i16 %a, ptr %src3.0, align 2
  %src3.1 = getelementptr inbounds %struct.pack, ptr %src3, i32 0, i32 0, i32 1
  store i16 %b, ptr %src3.1, align 2
  %src3.2 = getelementptr inbounds %struct.pack, ptr %src3, i32 0, i32 0, i32 2
  store i16 %c, ptr %src3.2, align 2
  %src3.3 = getelementptr inbounds %struct.pack, ptr %src3, i32 0, i32 0, i32 3
  store i16 %d, ptr %src3.3, align 2
  %src4.0 = getelementptr inbounds %struct.pack, ptr %src4, i32 0, i32 0, i32 0
  store i16 %a, ptr %src4.0, align 2
  %src4.1 = getelementptr inbounds %struct.pack, ptr %src4, i32 0, i32 0, i32 1
  store i16 %b, ptr %src4.1, align 2
  %src4.2 = getelementptr inbounds %struct.pack, ptr %src4, i32 0, i32 0, i32 2
  store i16 %c, ptr %src4.2, align 2
  %src4.3 = getelementptr inbounds %struct.pack, ptr %src4, i32 0, i32 0, i32 3
  store i16 %d, ptr %src4.3, align 2
  %src5.0 = getelementptr inbounds %struct.pack, ptr %src5, i32 0, i32 0, i32 0
  store i16 %a, ptr %src5.0, align 2
  %src5.1 = getelementptr inbounds %struct.pack, ptr %src5, i32 0, i32 0, i32 1
  store i16 %b, ptr %src5.1, align 2
  %src5.2 = getelementptr inbounds %struct.pack, ptr %src5, i32 0, i32 0, i32 2
  store i16 %c, ptr %src5.2, align 2
  %src5.3 = getelementptr inbounds %struct.pack, ptr %src5, i32 0, i32 0, i32 3
  store i16 %d, ptr %src5.3, align 2
  %src6.0 = getelementptr inbounds %struct.pack, ptr %src6, i32 0, i32 0, i32 0
  store i16 %a, ptr %src6.0, align 2
  %src6.1 = getelementptr inbounds %struct.pack, ptr %src6, i32 0, i32 0, i32 1
  store i16 %b, ptr %src6.1, align 2
  %src6.2 = getelementptr inbounds %struct.pack, ptr %src6, i32 0, i32 0, i32 2
  store i16 %c, ptr %src6.2, align 2
  %src6.3 = getelementptr inbounds %struct.pack, ptr %src6, i32 0, i32 0, i32 3
  store i16 %d, ptr %src6.3, align 2
  %src7.0 = getelementptr inbounds %struct.pack, ptr %src7, i32 0, i32 0, i32 0
  store i16 %a, ptr %src7.0, align 2
  %src7.1 = getelementptr inbounds %struct.pack, ptr %src7, i32 0, i32 0, i32 1
  store i16 %b, ptr %src7.1, align 2
  %src7.2 = getelementptr inbounds %struct.pack, ptr %src7, i32 0, i32 0, i32 2
  store i16 %c, ptr %src7.2, align 2
  %src7.3 = getelementptr inbounds %struct.pack, ptr %src7, i32 0, i32 0, i32 3
  store i16 %d, ptr %src7.3, align 2
  %src8.0 = getelementptr inbounds %struct.pack, ptr %src8, i32 0, i32 0, i32 0
  store i16 %a, ptr %src8.0, align 2
  %src8.1 = getelementptr inbounds %struct.pack, ptr %src8, i32 0, i32 0, i32 1
  store i16 %b, ptr %src8.1, align 2
  %src8.2 = getelementptr inbounds %struct.pack, ptr %src8, i32 0, i32 0, i32 2
  store i16 %c, ptr %src8.2, align 2
  %src8.3 = getelementptr inbounds %struct.pack, ptr %src8, i32 0, i32 0, i32 3
  store i16 %d, ptr %src8.3, align 2
  %src9.0 = getelementptr inbounds %struct.pack, ptr %src9, i32 0, i32 0, i32 0
  store i16 %a, ptr %src9.0, align 2
  %src9.1 = getelementptr inbounds %struct.pack, ptr %src9, i32 0, i32 0, i32 1
  store i16 %b, ptr %src9.1, align 2
  %src9.2 = getelementptr inbounds %struct.pack, ptr %src9, i32 0, i32 0, i32 2
  store i16 %c, ptr %src9.2, align 2
  %src9.3 = getelementptr inbounds %struct.pack, ptr %src9, i32 0, i32 0, i32 3
  store i16 %d, ptr %src9.3, align 2
  %src10.0 = getelementptr inbounds %struct.pack, ptr %src10, i32 0, i32 0, i32 0
  store i16 %a, ptr %src10.0, align 2
  %src10.1 = getelementptr inbounds %struct.pack, ptr %src10, i32 0, i32 0, i32 1
  store i16 %b, ptr %src10.1, align 2
  %src10.2 = getelementptr inbounds %struct.pack, ptr %src10, i32 0, i32 0, i32 2
  store i16 %c, ptr %src10.2, align 2
  %src10.3 = getelementptr inbounds %struct.pack, ptr %src10, i32 0, i32 0, i32 3
  store i16 %d, ptr %src10.3, align 2
  %src11.0 = getelementptr inbounds %struct.pack, ptr %src11, i32 0, i32 0, i32 0
  store i16 %a, ptr %src11.0, align 2
  %src11.1 = getelementptr inbounds %struct.pack, ptr %src11, i32 0, i32 0, i32 1
  store i16 %b, ptr %src11.1, align 2
  %src11.2 = getelementptr inbounds %struct.pack, ptr %src11, i32 0, i32 0, i32 2
  store i16 %c, ptr %src11.2, align 2
  %src11.3 = getelementptr inbounds %struct.pack, ptr %src11, i32 0, i32 0, i32 3
  store i16 %d, ptr %src11.3, align 2
  %src12.0 = getelementptr inbounds %struct.pack, ptr %src12, i32 0, i32 0, i32 0
  store i16 %a, ptr %src12.0, align 2
  %src12.1 = getelementptr inbounds %struct.pack, ptr %src12, i32 0, i32 0, i32 1
  store i16 %b, ptr %src12.1, align 2
  %src12.2 = getelementptr inbounds %struct.pack, ptr %src12, i32 0, i32 0, i32 2
  store i16 %c, ptr %src12.2, align 2
  %src12.3 = getelementptr inbounds %struct.pack, ptr %src12, i32 0, i32 0, i32 3
  store i16 %d, ptr %src12.3, align 2
  %src13.0 = getelementptr inbounds %struct.pack, ptr %src13, i32 0, i32 0, i32 0
  store i16 %a, ptr %src13.0, align 2
  %src13.1 = getelementptr inbounds %struct.pack, ptr %src13, i32 0, i32 0, i32 1
  store i16 %b, ptr %src13.1, align 2
  %src13.2 = getelementptr inbounds %struct.pack, ptr %src13, i32 0, i32 0, i32 2
  store i16 %c, ptr %src13.2, align 2
  %src13.3 = getelementptr inbounds %struct.pack, ptr %src13, i32 0, i32 0, i32 3
  store i16 %d, ptr %src13.3, align 2
  %src14.0 = getelementptr inbounds %struct.pack, ptr %src14, i32 0, i32 0, i32 0
  store i16 %a, ptr %src14.0, align 2
  %src14.1 = getelementptr inbounds %struct.pack, ptr %src14, i32 0, i32 0, i32 1
  store i16 %b, ptr %src14.1, align 2
  %src14.2 = getelementptr inbounds %struct.pack, ptr %src14, i32 0, i32 0, i32 2
  store i16 %c, ptr %src14.2, align 2
  %src14.3 = getelementptr inbounds %struct.pack, ptr %src14, i32 0, i32 0, i32 3
  store i16 %d, ptr %src14.3, align 2
  %src15.0 = getelementptr inbounds %struct.pack, ptr %src15, i32 0, i32 0, i32 0
  store i16 %a, ptr %src15.0, align 2
  %src15.1 = getelementptr inbounds %struct.pack, ptr %src15, i32 0, i32 0, i32 1
  store i16 %b, ptr %src15.1, align 2
  %src15.2 = getelementptr inbounds %struct.pack, ptr %src15, i32 0, i32 0, i32 2
  store i16 %c, ptr %src15.2, align 2
  %src15.3 = getelementptr inbounds %struct.pack, ptr %src15, i32 0, i32 0, i32 3
  store i16 %d, ptr %src15.3, align 2
  %src16.0 = getelementptr inbounds %struct.pack, ptr %src16, i32 0, i32 0, i32 0
  store i16 %a, ptr %src16.0, align 2
  %src16.1 = getelementptr inbounds %struct.pack, ptr %src16, i32 0, i32 0, i32 1
  store i16 %b, ptr %src16.1, align 2
  %src16.2 = getelementptr inbounds %struct.pack, ptr %src16, i32 0, i32 0, i32 2
  store i16 %c, ptr %src16.2, align 2
  %src16.3 = getelementptr inbounds %struct.pack, ptr %src16, i32 0, i32 0, i32 3
  store i16 %d, ptr %src16.3, align 2
  %src17.0 = getelementptr inbounds %struct.pack, ptr %src17, i32 0, i32 0, i32 0
  store i16 %a, ptr %src17.0, align 2
  %src17.1 = getelementptr inbounds %struct.pack, ptr %src17, i32 0, i32 0, i32 1
  store i16 %b, ptr %src17.1, align 2
  %src17.2 = getelementptr inbounds %struct.pack, ptr %src17, i32 0, i32 0, i32 2
  store i16 %c, ptr %src17.2, align 2
  %src17.3 = getelementptr inbounds %struct.pack, ptr %src17, i32 0, i32 0, i32 3
  store i16 %d, ptr %src17.3, align 2
  %src18.0 = getelementptr inbounds %struct.pack, ptr %src18, i32 0, i32 0, i32 0
  store i16 %a, ptr %src18.0, align 2
  %src18.1 = getelementptr inbounds %struct.pack, ptr %src18, i32 0, i32 0, i32 1
  store i16 %b, ptr %src18.1, align 2
  %src18.2 = getelementptr inbounds %struct.pack, ptr %src18, i32 0, i32 0, i32 2
  store i16 %c, ptr %src18.2, align 2
  %src18.3 = getelementptr inbounds %struct.pack, ptr %src18, i32 0, i32 0, i32 3
  store i16 %d, ptr %src18.3, align 2
  %src19.0 = getelementptr inbounds %struct.pack, ptr %src19, i32 0, i32 0, i32 0
  store i16 %a, ptr %src19.0, align 2
  %src19.1 = getelementptr inbounds %struct.pack, ptr %src19, i32 0, i32 0, i32 1
  store i16 %b, ptr %src19.1, align 2
  %src19.2 = getelementptr inbounds %struct.pack, ptr %src19, i32 0, i32 0, i32 2
  store i16 %c, ptr %src19.2, align 2
  %src19.3 = getelementptr inbounds %struct.pack, ptr %src19, i32 0, i32 0, i32 3
  store i16 %d, ptr %src19.3, align 2
  %s.0 = getelementptr inbounds %struct.pack, ptr %s, i32 0, i32 0, i32 0
  store i16 %a, ptr %s.0, align 2
  %s.1 = getelementptr inbounds %struct.pack, ptr %s, i32 0, i32 0, i32 1
  store i16 %b, ptr %s.1, align 2
  %s.2 = getelementptr inbounds %struct.pack, ptr %s, i32 0, i32 0, i32 2
  store i16 %c, ptr %s.2, align 2
  %s.3 = getelementptr inbounds %struct.pack, ptr %s, i32 0, i32 0, i32 3
  store i16 %d, ptr %s.3, align 2
  br label %c0

c0:
  %c0.i = phi i32 [ 0, %entry ], [ %c0.n, %c0 ]
  %c0.sp = getelementptr inbounds %struct.pack, ptr %src0, i32 0, i32 0, i32 %c0.i
  %c0.v = load i16, ptr %c0.sp, align 2
  %c0.dp = getelementptr inbounds %struct.pack, ptr %t0, i32 0, i32 0, i32 %c0.i
  store i16 %c0.v, ptr %c0.dp, align 2
  %c0.n = add nuw nsw i32 %c0.i, 1
  %c0.e = icmp eq i32 %c0.n, 4
  br i1 %c0.e, label %m0, label %c0

m0:
  br label %c1

c1:
  %c1.i = phi i32 [ 0, %m0 ], [ %c1.n, %c1 ]
  %c1.sp = getelementptr inbounds %struct.pack, ptr %src1, i32 0, i32 0, i32 %c1.i
  %c1.v = load i16, ptr %c1.sp, align 2
  %c1.dp = getelementptr inbounds %struct.pack, ptr %t1, i32 0, i32 0, i32 %c1.i
  store i16 %c1.v, ptr %c1.dp, align 2
  %c1.n = add nuw nsw i32 %c1.i, 1
  %c1.e = icmp eq i32 %c1.n, 4
  br i1 %c1.e, label %m1, label %c1

m1:
  br label %c2

c2:
  %c2.i = phi i32 [ 0, %m1 ], [ %c2.n, %c2 ]
  %c2.sp = getelementptr inbounds %struct.pack, ptr %src2, i32 0, i32 0, i32 %c2.i
  %c2.v = load i16, ptr %c2.sp, align 2
  %c2.dp = getelementptr inbounds %struct.pack, ptr %t2, i32 0, i32 0, i32 %c2.i
  store i16 %c2.v, ptr %c2.dp, align 2
  %c2.n = add nuw nsw i32 %c2.i, 1
  %c2.e = icmp eq i32 %c2.n, 4
  br i1 %c2.e, label %m2, label %c2

m2:
  br label %c3

c3:
  %c3.i = phi i32 [ 0, %m2 ], [ %c3.n, %c3 ]
  %c3.sp = getelementptr inbounds %struct.pack, ptr %src3, i32 0, i32 0, i32 %c3.i
  %c3.v = load i16, ptr %c3.sp, align 2
  %c3.dp = getelementptr inbounds %struct.pack, ptr %t3, i32 0, i32 0, i32 %c3.i
  store i16 %c3.v, ptr %c3.dp, align 2
  %c3.n = add nuw nsw i32 %c3.i, 1
  %c3.e = icmp eq i32 %c3.n, 4
  br i1 %c3.e, label %m3, label %c3

m3:
  br label %c4

c4:
  %c4.i = phi i32 [ 0, %m3 ], [ %c4.n, %c4 ]
  %c4.sp = getelementptr inbounds %struct.pack, ptr %src4, i32 0, i32 0, i32 %c4.i
  %c4.v = load i16, ptr %c4.sp, align 2
  %c4.dp = getelementptr inbounds %struct.pack, ptr %t4, i32 0, i32 0, i32 %c4.i
  store i16 %c4.v, ptr %c4.dp, align 2
  %c4.n = add nuw nsw i32 %c4.i, 1
  %c4.e = icmp eq i32 %c4.n, 4
  br i1 %c4.e, label %m4, label %c4

m4:
  br label %c5

c5:
  %c5.i = phi i32 [ 0, %m4 ], [ %c5.n, %c5 ]
  %c5.sp = getelementptr inbounds %struct.pack, ptr %src5, i32 0, i32 0, i32 %c5.i
  %c5.v = load i16, ptr %c5.sp, align 2
  %c5.dp = getelementptr inbounds %struct.pack, ptr %t5, i32 0, i32 0, i32 %c5.i
  store i16 %c5.v, ptr %c5.dp, align 2
  %c5.n = add nuw nsw i32 %c5.i, 1
  %c5.e = icmp eq i32 %c5.n, 4
  br i1 %c5.e, label %m5, label %c5

m5:
  br label %c6

c6:
  %c6.i = phi i32 [ 0, %m5 ], [ %c6.n, %c6 ]
  %c6.sp = getelementptr inbounds %struct.pack, ptr %src6, i32 0, i32 0, i32 %c6.i
  %c6.v = load i16, ptr %c6.sp, align 2
  %c6.dp = getelementptr inbounds %struct.pack, ptr %t6, i32 0, i32 0, i32 %c6.i
  store i16 %c6.v, ptr %c6.dp, align 2
  %c6.n = add nuw nsw i32 %c6.i, 1
  %c6.e = icmp eq i32 %c6.n, 4
  br i1 %c6.e, label %m6, label %c6

m6:
  br label %c7

c7:
  %c7.i = phi i32 [ 0, %m6 ], [ %c7.n, %c7 ]
  %c7.sp = getelementptr inbounds %struct.pack, ptr %src7, i32 0, i32 0, i32 %c7.i
  %c7.v = load i16, ptr %c7.sp, align 2
  %c7.dp = getelementptr inbounds %struct.pack, ptr %t7, i32 0, i32 0, i32 %c7.i
  store i16 %c7.v, ptr %c7.dp, align 2
  %c7.n = add nuw nsw i32 %c7.i, 1
  %c7.e = icmp eq i32 %c7.n, 4
  br i1 %c7.e, label %m7, label %c7

m7:
  br label %c8

c8:
  %c8.i = phi i32 [ 0, %m7 ], [ %c8.n, %c8 ]
  %c8.sp = getelementptr inbounds %struct.pack, ptr %src8, i32 0, i32 0, i32 %c8.i
  %c8.v = load i16, ptr %c8.sp, align 2
  %c8.dp = getelementptr inbounds %struct.pack, ptr %t8, i32 0, i32 0, i32 %c8.i
  store i16 %c8.v, ptr %c8.dp, align 2
  %c8.n = add nuw nsw i32 %c8.i, 1
  %c8.e = icmp eq i32 %c8.n, 4
  br i1 %c8.e, label %m8, label %c8

m8:
  br label %c9

c9:
  %c9.i = phi i32 [ 0, %m8 ], [ %c9.n, %c9 ]
  %c9.sp = getelementptr inbounds %struct.pack, ptr %src9, i32 0, i32 0, i32 %c9.i
  %c9.v = load i16, ptr %c9.sp, align 2
  %c9.dp = getelementptr inbounds %struct.pack, ptr %t9, i32 0, i32 0, i32 %c9.i
  store i16 %c9.v, ptr %c9.dp, align 2
  %c9.n = add nuw nsw i32 %c9.i, 1
  %c9.e = icmp eq i32 %c9.n, 4
  br i1 %c9.e, label %m9, label %c9

m9:
  br label %c10

c10:
  %c10.i = phi i32 [ 0, %m9 ], [ %c10.n, %c10 ]
  %c10.sp = getelementptr inbounds %struct.pack, ptr %src10, i32 0, i32 0, i32 %c10.i
  %c10.v = load i16, ptr %c10.sp, align 2
  %c10.dp = getelementptr inbounds %struct.pack, ptr %t10, i32 0, i32 0, i32 %c10.i
  store i16 %c10.v, ptr %c10.dp, align 2
  %c10.n = add nuw nsw i32 %c10.i, 1
  %c10.e = icmp eq i32 %c10.n, 4
  br i1 %c10.e, label %m10, label %c10

m10:
  br label %c11

c11:
  %c11.i = phi i32 [ 0, %m10 ], [ %c11.n, %c11 ]
  %c11.sp = getelementptr inbounds %struct.pack, ptr %src11, i32 0, i32 0, i32 %c11.i
  %c11.v = load i16, ptr %c11.sp, align 2
  %c11.dp = getelementptr inbounds %struct.pack, ptr %t11, i32 0, i32 0, i32 %c11.i
  store i16 %c11.v, ptr %c11.dp, align 2
  %c11.n = add nuw nsw i32 %c11.i, 1
  %c11.e = icmp eq i32 %c11.n, 4
  br i1 %c11.e, label %m11, label %c11

m11:
  br label %c12

c12:
  %c12.i = phi i32 [ 0, %m11 ], [ %c12.n, %c12 ]
  %c12.sp = getelementptr inbounds %struct.pack, ptr %src12, i32 0, i32 0, i32 %c12.i
  %c12.v = load i16, ptr %c12.sp, align 2
  %c12.dp = getelementptr inbounds %struct.pack, ptr %t12, i32 0, i32 0, i32 %c12.i
  store i16 %c12.v, ptr %c12.dp, align 2
  %c12.n = add nuw nsw i32 %c12.i, 1
  %c12.e = icmp eq i32 %c12.n, 4
  br i1 %c12.e, label %m12, label %c12

m12:
  br label %c13

c13:
  %c13.i = phi i32 [ 0, %m12 ], [ %c13.n, %c13 ]
  %c13.sp = getelementptr inbounds %struct.pack, ptr %src13, i32 0, i32 0, i32 %c13.i
  %c13.v = load i16, ptr %c13.sp, align 2
  %c13.dp = getelementptr inbounds %struct.pack, ptr %t13, i32 0, i32 0, i32 %c13.i
  store i16 %c13.v, ptr %c13.dp, align 2
  %c13.n = add nuw nsw i32 %c13.i, 1
  %c13.e = icmp eq i32 %c13.n, 4
  br i1 %c13.e, label %m13, label %c13

m13:
  br label %c14

c14:
  %c14.i = phi i32 [ 0, %m13 ], [ %c14.n, %c14 ]
  %c14.sp = getelementptr inbounds %struct.pack, ptr %src14, i32 0, i32 0, i32 %c14.i
  %c14.v = load i16, ptr %c14.sp, align 2
  %c14.dp = getelementptr inbounds %struct.pack, ptr %t14, i32 0, i32 0, i32 %c14.i
  store i16 %c14.v, ptr %c14.dp, align 2
  %c14.n = add nuw nsw i32 %c14.i, 1
  %c14.e = icmp eq i32 %c14.n, 4
  br i1 %c14.e, label %m14, label %c14

m14:
  br label %c15

c15:
  %c15.i = phi i32 [ 0, %m14 ], [ %c15.n, %c15 ]
  %c15.sp = getelementptr inbounds %struct.pack, ptr %src15, i32 0, i32 0, i32 %c15.i
  %c15.v = load i16, ptr %c15.sp, align 2
  %c15.dp = getelementptr inbounds %struct.pack, ptr %t15, i32 0, i32 0, i32 %c15.i
  store i16 %c15.v, ptr %c15.dp, align 2
  %c15.n = add nuw nsw i32 %c15.i, 1
  %c15.e = icmp eq i32 %c15.n, 4
  br i1 %c15.e, label %m15, label %c15

m15:
  br label %c16

c16:
  %c16.i = phi i32 [ 0, %m15 ], [ %c16.n, %c16 ]
  %c16.sp = getelementptr inbounds %struct.pack, ptr %src16, i32 0, i32 0, i32 %c16.i
  %c16.v = load i16, ptr %c16.sp, align 2
  %c16.dp = getelementptr inbounds %struct.pack, ptr %t16, i32 0, i32 0, i32 %c16.i
  store i16 %c16.v, ptr %c16.dp, align 2
  %c16.n = add nuw nsw i32 %c16.i, 1
  %c16.e = icmp eq i32 %c16.n, 4
  br i1 %c16.e, label %m16, label %c16

m16:
  br label %c17

c17:
  %c17.i = phi i32 [ 0, %m16 ], [ %c17.n, %c17 ]
  %c17.sp = getelementptr inbounds %struct.pack, ptr %src17, i32 0, i32 0, i32 %c17.i
  %c17.v = load i16, ptr %c17.sp, align 2
  %c17.dp = getelementptr inbounds %struct.pack, ptr %t17, i32 0, i32 0, i32 %c17.i
  store i16 %c17.v, ptr %c17.dp, align 2
  %c17.n = add nuw nsw i32 %c17.i, 1
  %c17.e = icmp eq i32 %c17.n, 4
  br i1 %c17.e, label %m17, label %c17

m17:
  br label %c18

c18:
  %c18.i = phi i32 [ 0, %m17 ], [ %c18.n, %c18 ]
  %c18.sp = getelementptr inbounds %struct.pack, ptr %src18, i32 0, i32 0, i32 %c18.i
  %c18.v = load i16, ptr %c18.sp, align 2
  %c18.dp = getelementptr inbounds %struct.pack, ptr %t18, i32 0, i32 0, i32 %c18.i
  store i16 %c18.v, ptr %c18.dp, align 2
  %c18.n = add nuw nsw i32 %c18.i, 1
  %c18.e = icmp eq i32 %c18.n, 4
  br i1 %c18.e, label %m18, label %c18

m18:
  br label %c19

c19:
  %c19.i = phi i32 [ 0, %m18 ], [ %c19.n, %c19 ]
  %c19.sp = getelementptr inbounds %struct.pack, ptr %src19, i32 0, i32 0, i32 %c19.i
  %c19.v = load i16, ptr %c19.sp, align 2
  %c19.dp = getelementptr inbounds %struct.pack, ptr %t19, i32 0, i32 0, i32 %c19.i
  store i16 %c19.v, ptr %c19.dp, align 2
  %c19.n = add nuw nsw i32 %c19.i, 1
  %c19.e = icmp eq i32 %c19.n, 4
  br i1 %c19.e, label %m19, label %c19

m19:
  br label %c20

c20:
  %c20.i = phi i32 [ 0, %m19 ], [ %c20.n, %c20 ]
  %c20.sp = getelementptr inbounds %struct.pack, ptr %s, i32 0, i32 0, i32 %c20.i
  %c20.v = load i16, ptr %c20.sp, align 2
  %c20.dp = getelementptr inbounds %struct.pack, ptr %u1, i32 0, i32 0, i32 %c20.i
  store i16 %c20.v, ptr %c20.dp, align 2
  %c20.n = add nuw nsw i32 %c20.i, 1
  %c20.e = icmp eq i32 %c20.n, 4
  br i1 %c20.e, label %m20, label %c20

m20:
  br label %c21

c21:
  %c21.i = phi i32 [ 0, %m20 ], [ %c21.n, %c21 ]
  %c21.sp = getelementptr inbounds %struct.pack, ptr %u1, i32 0, i32 0, i32 %c21.i
  %c21.v = load i16, ptr %c21.sp, align 2
  %c21.dp = getelementptr inbounds %struct.pack, ptr %u2, i32 0, i32 0, i32 %c21.i
  store i16 %c21.v, ptr %c21.dp, align 2
  %c21.n = add nuw nsw i32 %c21.i, 1
  %c21.e = icmp eq i32 %c21.n, 4
  br i1 %c21.e, label %m21, label %c21

m21:
  %w0 = call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %t0)
  %w1 = call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %t1)
  %w2 = call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %t2)
  %w3 = call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %t3)
  %w4 = call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %t4)
  %w5 = call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %t5)
  %w6 = call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %t6)
  %w7 = call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %t7)
  %w8 = call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %t8)
  %w9 = call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %t9)
  %w10 = call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %t10)
  %w11 = call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %t11)
  %w12 = call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %t12)
  %w13 = call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %t13)
  %w14 = call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %t14)
  %w15 = call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %t15)
  %w16 = call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %t16)
  %w17 = call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %t17)
  %w18 = call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %t18)
  %w19 = call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %t19)
  %wu = call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %u2)
  ret void
}
