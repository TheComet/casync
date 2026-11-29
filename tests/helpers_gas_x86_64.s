.section .note.GNU-stack

.section .text
  .global is_stack_aligned_16

is_stack_aligned_16:
  lea 8(%rsp), %rax
  and $15, %rax
  sete %al
  ret
