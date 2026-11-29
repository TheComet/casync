.section .note.GNU-stack

.section .text
  .global is_stack_aligned_16

is_stack_aligned_16:
  lea 4(%esp), %eax
  and $15, %eax
  sete %al
  ret

