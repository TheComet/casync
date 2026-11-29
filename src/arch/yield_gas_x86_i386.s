.section .note.GNU-stack

# System V i386 ABI:
#   Caller-Saved : EBX, EBP, ESI, EDI

.section .text
  .extern casync_exit
  .extern casync_next
  .global casync_get_cw
  .global casync_get_csr
  .global casync_task_return_trampoline
  .global casync_yield
  .global casync_restore

casync_get_cw:
  movl      4(%esp), %eax
  fnstcw    (%eax)
  ret
casync_get_csr:
  movl      4(%esp), %eax
  stmxcsr   (%eax)
  ret

casync_task_return_trampoline:
  subl      $12, %esp           # Align stack to 16 for C function call
  pushl     %eax                # Push return code as argument 1
  pushl     $0                  # return address (casync_exit is no-return)
  jmp       casync_exit

casync_yield:
  pushfl
  pushl     %ebx
  pushl     %ebp
  pushl     %esi
  pushl     %edi

  subl      $8, %esp
  fnstcw    0(%esp)
  stmxcsr   4(%esp)

  push      %esp
  call      casync_next
  movl      %eax, 4(%esp)

casync_restore:
  movl      4(%esp), %esp       # esp = argument 1

  fldcw     0(%esp)
  ldmxcsr   4(%esp)
  addl      $8, %esp

  popl      %edi
  popl      %esi
  popl      %ebp
  popl      %ebx
  popfl

  ret
