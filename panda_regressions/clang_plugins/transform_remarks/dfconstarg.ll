; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; Remarks of DFConstArgPass (-panda-transform-remarks): why a constant passed to a dataflow module stays a parameter.
; @stage gets two different constants; @tap is always given @coef, which it writes; @addr always gets 5, but its
; address is taken; @fold always gets 3 and loses the parameter, with no remark.
; ARGS: -panda-transform-remarks
; EXPECT: define i32 @stage(i32 %k, i32 %x)
; EXPECT: define i32 @tap(ptr %c, i32 %x)
; EXPECT: define i32 @addr(i32 %k, i32 %x)
; EXPECT-STDERR: remark: dataflow-constant-arguments: in function 'stage': the value of parameter 'k' is not moved into the dataflow module: the calls pass different values
; EXPECT-STDERR: remark: dataflow-constant-arguments: in function 'tap': the value of parameter 'c' is not moved into the dataflow module: every call passes 'coef', but it is not constant
; EXPECT-STDERR: remark: dataflow-constant-arguments: in function 'addr': the constants always passed to parameter 'k' are not moved into the dataflow module: its address is taken
; EXPECT-STDERR-IMPLICIT-NOT: 'fold'

@coef = internal global [4 x i32] [i32 1, i32 2, i32 3, i32 4], align 4
@fp = global ptr null, align 4

define i32 @stage(i32 %k, i32 %x) {
entry:
  %r = mul i32 %k, %x
  ret i32 %r
}

define i32 @tap(ptr %c, i32 %x) {
entry:
  %v = load i32, ptr %c, align 4
  store i32 %x, ptr %c, align 4
  %r = mul i32 %v, %x
  ret i32 %r
}

define i32 @addr(i32 %k, i32 %x) {
entry:
  %r = add i32 %k, %x
  ret i32 %r
}

define i32 @fold(i32 %k, i32 %x) {
entry:
  %r = sub i32 %x, %k
  ret i32 %r
}

define i32 @top(i32 %x) {
entry:
  store ptr @addr, ptr @fp, align 4
  %a = call i32 @stage(i32 7, i32 %x)
  %b = call i32 @stage(i32 9, i32 %a)
  %c = call i32 @tap(ptr @coef, i32 %b)
  %d = call i32 @addr(i32 5, i32 %c)
  %e = call i32 @fold(i32 3, i32 %d)
  ret i32 %e
}
