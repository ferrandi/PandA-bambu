; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; Remarks of DFConstArgPass (-panda-transform-remarks) on arrays that every call passes but that are not known to be
; constant in the module: @coef has external linkage (as with --expose-globals), so another file may write it, and
; @ecoef is only declared here, so its contents are not known.
; ARGS: -panda-transform-remarks
; EXPECT: define i32 @tap(ptr %c, i32 %x)
; EXPECT: define i32 @stage(ptr %k, i32 %x)
; EXPECT-STDERR: in function 'stage': the value of parameter 'k' is not moved into the dataflow module: every call passes 'ecoef', but its contents are not known in this module
; EXPECT-STDERR: in function 'tap': the value of parameter 'c' is not moved into the dataflow module: every call passes 'coef', but it is not constant and is visible outside this module
; EXPECT-STDERR-IMPLICIT-NOT: declare it const if it never changes

@coef = global [4 x i32] [i32 1, i32 2, i32 3, i32 4], align 4
@ecoef = external constant [4 x i32], align 4

define i32 @tap(ptr %c, i32 %x) {
entry:
  %v = load i32, ptr %c, align 4
  %r = mul i32 %v, %x
  ret i32 %r
}

define i32 @stage(ptr %k, i32 %x) {
entry:
  %v = load i32, ptr %k, align 4
  %r = mul i32 %v, %x
  ret i32 %r
}

define i32 @top(i32 %x) {
entry:
  %c = call i32 @tap(ptr @coef, i32 %x)
  %d = call i32 @stage(ptr @ecoef, i32 %c)
  ret i32 %d
}
