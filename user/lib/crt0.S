.section .text
.global _start
_start:
    xor %ebp, %ebp
    and $-16, %rsp
    call main
    mov %eax, %edi
    call exit
    ud2

.section .note.GNU-stack, "", @progbits
